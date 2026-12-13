#include "world.hpp"

#include <iostream>
#include <stdexcept>

#include "collision/object_info.hpp"
#include "destroyed_object.hpp"
#include "utils/allocnum.hpp"
#include "player_character.hpp"
#include "net/utils.hpp"
#include "marker.hpp"
#include "utils/math.hpp"
#include "utils/chatcolors.hpp"
#include "utils/format.hpp"
#include "utils/random.hpp"
#include "utils/cvars.hpp"
#include "mapgen/map_layout_file.hpp"
#include "mapgen/map_layout_sync.hpp"
#include "mapgen/graph_gen.hpp"
#include "utils/hash.hpp"

CVAR(uint8_t, w_road_beams, CV_NONE, 0, 0, 1);

game::World::World(const collision::DynamicsWorldInfo& col_info, const WorldInfo& world_info)
    : DynamicsWorld(col_info), Scheduler(time_ms_), type_(world_info.type)
{
    if (world_info.type == WORLD_TYPE_MAP)
    {
        map_.emplace(*this, world_info.mapname);
    }
    else if (world_info.type == WORLD_TYPE_PROCEDURAL)
    {
        InitProcComponent(world_info);
    }
    else
    {
        throw std::runtime_error("Invalid world type");
    }

    GetBtWorld().setForceUpdateAllAabbs(false);
}

void game::World::SendInitData(Player& player, net::OutMessage& msg)
{
    msg.Write(type_);

    if (type_ == WORLD_TYPE_MAP)
    {
        msg.Write(net::MapName(map_->GetName()));
    }
    else
    {
        msg.Write(proc_->map.cfg.seed);
        msg.Write(proc_->map.cfg.chunks);
    }

    msg.Write<net::ObjCount>(destroyed_objs_.size());
    for (auto objnum : destroyed_objs_)
    {
        msg.Write(objnum);
    }
}

net::EntNum game::World::GetNewEntnum()
{
    auto entnum = utils::AllocNum(ents_, last_entnum_);

    if (!entnum)
        throw std::runtime_error("Max entities reached");

    return entnum;
}

void game::World::RegisterEntity(std::unique_ptr<Entity> ent)
{
    auto& entslot = ents_[ent->GetEntNum()];

    if (entslot)
        throw std::runtime_error("Attempted to register entity with an occupied entnum");

    entslot = std::move(ent);
}

void game::World::Update(int64_t delta_time)
{
    time_ms_ += delta_time;
    float delta_s = static_cast<float>(delta_time) * 0.001f;
    // GetBtWorld().stepSimulation(delta_s, 1, delta_s);
    GetBtWorld().stepSimulation(delta_s, 2, delta_s * 0.5f);

    HandleContacts();

    RunTasks();

    // update entities
    for (auto it = ents_.begin(); it != ents_.end();)
    {
        it->second->TryUpdate();

        if (it->second->IsRemoved())
            it = ents_.erase(it);
        else
            ++it;
    }

    UpdateChunks();

    // debug
    if (w_road_beams.Get() > 0)
    {
        DrawRoadGraphBeams();
    }
}

void game::World::FinishFrame()
{
    ResetMsg();
    ResetLocalMsgs();

    // reset ent msgs
    for (auto& [entnum, ent] : ents_)
    {
        ent->FinalizeFrame();
    }
}

void game::World::DestructibleDestroyed(net::ObjNum num, std::unique_ptr<MapObjectCollision> col)
{
    auto& destroyed_obj = Spawn<DestroyedObject>(std::move(col));

    Schedule(120000, [this, num] { RespawnObj(num); });
}

game::Entity* game::World::GetEntity(net::EntNum entnum)
{
    auto it = ents_.find(entnum);
    if (it == ents_.end())
        return nullptr;

    return it->second.get();
}

void game::World::RespawnObj(net::ObjNum objnum)
{
    if (destroyed_objs_.erase(objnum) == 0)
        return;

    if (map_)
        map_->SpawnObj(objnum);
    else if (proc_)
        proc_->chunk_manager.SpawnObj(objnum);
    
    SendObjRespawnedMsg(objnum);
}

const game::UseTarget* game::World::GetBestUseTarget(PlayerCharacter& character, UseTargetQueryResult& res)
{
    const float radius = 5.0f;
    
    struct UseTargetAabbCallback : public btBroadphaseAabbCallback
    {
        PlayerCharacter& character;
        glm::dvec3 pos;
        const UseTarget* best_target = nullptr;
        float best_dist = std::numeric_limits<float>::max();
        UseTargetQueryResult& best_res;
        float radius = 2.0f;

        UseTargetAabbCallback(PlayerCharacter& character, UseTargetQueryResult& res) : character(character), pos(character.GetRoot().GetGlobalPosition()), best_res(res)
        {
            auto rideable_entity = dynamic_cast<Entity*>(character.GetRideable());
            if (rideable_entity)
            {
                radius = 5.0f;
                pos = rideable_entity->GetRoot().GetGlobalPosition();
            }
        }

        virtual bool process(const btBroadphaseProxy* proxy)
        {
            auto obj = reinterpret_cast<const btCollisionObject*>(proxy->m_clientObject);

            collision::ObjectType type;
            collision::ObjectFlags flags;
            collision::ObjectCallback* obj_cb;
            collision::GetObjectInfo(obj, type, flags, obj_cb);

            if ((flags & collision::OF_USABLE) == 0 || !obj_cb)
                return true;
            
            auto usable = dynamic_cast<Usable*>(obj_cb);
            if (!usable)
                return true;

            auto& matrix = usable->GetWSTransformMatrix();

            for (const auto& target : usable->GetUseTargets())
            {
                auto pos_world = matrix.TransformPoint(target.position);

                auto dist = glm::length(glm::vec3(pos - pos_world));
                if (dist < radius && dist < best_dist)
                {
                    UseTargetQueryResult res{};
                    if (!usable->QueryUseTarget(character, target.id, res))
                        continue;

                    best_res = res;
                    best_dist = dist;
                    best_target = &target;
                }
            }

            return true;
        }
    };

    UseTargetAabbCallback cb(character, res);
    btVector3 min(cb.pos.x - radius, cb.pos.y - radius, cb.pos.z - radius);
    btVector3 max(cb.pos.x + radius, cb.pos.y + radius, cb.pos.z + radius);

    GetBtBroadphase().aabbTest(min, max, cb);
    return cb.best_target;
}

const assets::Graph* game::World::GetRoadGraph() const
{
    if (proc_)
    {
        return &proc_->graph;
    }

    return map_->GetMap().GetGraph("roads");
}

const std::span<const FarTransform> game::World::GetLocations(const std::string& name) const
{
    if (map_)
        return map_->GetMap().GetLocations(name);

    auto it = locations_.find(name);
    return it != locations_.end() ? std::span(it->second) : std::span<const FarTransform>();
}

bool game::World::TraceBullet(const glm::dvec3& start, const glm::dvec3& end, HumanCharacter* shooter,
                              glm::dvec3& out_hit_pos, collision::ObjectCallback** out_hit_obj_cb)
{
    auto hit_obj = TraceBulletInternal(start, end, shooter, out_hit_pos);

    if (!hit_obj)
    {
        return false;
    }

    if (out_hit_obj_cb)
    {
        *out_hit_obj_cb = collision::GetObjectCallback(hit_obj);
    }

    return true;
}

static uint32_t GetMaterialColor(collision::Material material)
{
    switch (material)
    {
    case collision::PM_STONE:
        return 0xFFFFFF;
    case collision::PM_DIRT:
        return 0x224488;
    case collision::PM_GRASS:
        return 0x00FF00;
    case collision::PM_WOOD:
        return 0x0000FF;
    case collision::PM_METAL:
        return 0x0077FF;
    case collision::PM_GLASS:
        return 0xFF7700;
    case collision::PM_FLESH:
        return 0xFF00FF;
    default:
        return 0xFFFFFF;
    }
}

static std::string GetMaterialImpactFx(collision::Material material)
{
    switch (material)
    {
    case collision::PM_STONE:
        return "impact_stone";
    case collision::PM_DIRT:
        return "impact_dirt";
    case collision::PM_GRASS:
        return "impact_grass";
    case collision::PM_WOOD:
        return "impact_wood";
    case collision::PM_METAL:
        return "impact_metal";
    case collision::PM_GLASS:
        return "impact_glass";
    case collision::PM_FLESH:
        return "impact_flesh";
    default:
        return "impact_stone";
    }
}

void game::World::FireBullet(const BulletInfo& bullet)
{
    glm::dvec3 hit_pos;
    glm::vec3 hit_normal;
    collision::Material material;
    auto hit_obj = TraceBulletInternal(bullet.start, bullet.end, bullet.shooter, hit_pos, &hit_normal, &material);
    if (!hit_obj)
    {
        // Beam(bullet.start, bullet.end, 0x0044DD, 0.04f);
        return;
    }
    
    hit_normal = glm::normalize(hit_normal);

    auto obj_cb = collision::GetObjectCallback(hit_obj);
    if (obj_cb)
    {
        // apply damage
        DamageInfo damage{};
        damage.type = DAMAGE_BULLET;
        damage.damage = bullet.damage;
        damage.impulse = bullet.impulse;
        damage.from_pos = bullet.start;
        damage.impact_pos = hit_pos;
        damage.inflictor = bullet.shooter;
        damage.hit_object = hit_obj;
        damage.normal = hit_normal;
        damage.direct_hit = true;
        obj_cb->ReceiveDamage(damage);
    }

    // TODO: remove
    // const float box_extent = 0.1f;
    // BeamBox(hit_pos - box_extent, hit_pos + box_extent, GetMaterialColor(material), 1.0f);
    
    // Beam(bullet.start, hit_pos, 0x0044DD, 0.04f);

    // effect
    Effect(GetMaterialImpactFx(material), hit_pos, hit_normal);
}

void game::World::MakeExplosion(const ExplosionInfo& explo)
{
    struct ToDestroy
    {
        net::ObjNum num = 0;
        MapObjectBreakInfo break_info{};
    };

    static std::vector<ToDestroy> to_destroy;

    struct ExplosionAabbCallback : btBroadphaseAabbCallback
    {
        const ExplosionInfo& explo;

        ExplosionAabbCallback(const ExplosionInfo& explo) : explo(explo)
        {
        }
        
        virtual bool process(const btBroadphaseProxy* proxy)
        {
            auto obj = reinterpret_cast<const btCollisionObject*>(proxy->m_clientObject);
            auto flags = collision::GetObjectFlags(obj);
            auto obj_cb = collision::GetObjectCallback(obj);

            if (!obj_cb || (flags & (collision::OF_EXPLOSION_DAMAGE | collision::OF_DESTRUCTIBLE)) == 0)
                return true;

            auto& world_trans = obj->getWorldTransform();
            auto bt_pos = world_trans.getOrigin();
            bt_pos += world_trans.getBasis() * btVector3(0.0f, 0.0f, 0.7f);
            glm::dvec3 pos(bt_pos.x(), bt_pos.y(), bt_pos.z());

            auto distance = glm::length(glm::vec3(explo.center - pos));
            if (distance > explo.radius && obj_cb != explo.direct_hit)
                return true; // out of radius 

            auto factor = glm::max(0.1f, 1.0f - (distance / explo.radius));
            float impulse = explo.impulse * factor;
            auto normal = glm::normalize(explo.center - pos);

            if (flags & collision::OF_DESTRUCTIBLE)
            {
                auto col = dynamic_cast<MapObjectCollision*>(obj_cb);
                if (!col)
                    return true;

                if (impulse > col->GetDestroyThreshold())
                {
                    auto& td = to_destroy.emplace_back();
                    td.num = col->GetNum();
                    td.break_info.from_pos = explo.center;
                    td.break_info.hit_pos = pos;
                    td.break_info.impulse = impulse;
                }
            }
            
            if (flags & collision::OF_EXPLOSION_DAMAGE)
            {
                DamageInfo damage{};
                damage.type = DAMAGE_EXPLOSION;
                damage.damage = explo.damage * factor;
                damage.impulse = impulse;
                damage.from_pos = explo.center;
                damage.impact_pos = pos;
                damage.inflictor = explo.inflictor;
                damage.hit_object = obj;
                damage.normal = normal;
                damage.direct_hit = explo.direct_hit == obj_cb;
                obj_cb->ReceiveDamage(damage);
            }

            return true;
        }

    };

    ExplosionAabbCallback cb{explo};
    btVector3 min(explo.center.x - explo.radius, explo.center.y - explo.radius, explo.center.z - explo.radius);
    btVector3 max(explo.center.x + explo.radius, explo.center.y + explo.radius, explo.center.z + explo.radius);

    GetBtBroadphase().aabbTest(min, max, cb);

    for (auto td : to_destroy)
    {
        DestroyObject(td.num, td.break_info);
    }
    to_destroy.clear();

}

void game::World::Beam(const glm::dvec3& start, const glm::dvec3& end, uint32_t color, float time)
{
    auto msg = BeginLocalMsg(start, 500.0f, net::MSG_BEAM);
    net::WriteFarPosition(msg, start);
    net::WriteFarPosition(msg, end);
    net::WriteRGB(msg, color);
    msg.Write<net::BeamTimeQ>(time);
}

void game::World::BeamBox(const glm::dvec3& min, const glm::dvec3& max, uint32_t color, float time)
{
    const glm::dvec3& p0 = min;
    const glm::dvec3 p1(max.x, min.y, min.z);
    const glm::dvec3 p2(max.x, max.y, min.z);
    const glm::dvec3 p3(min.x, max.y, min.z);
    const glm::dvec3 p4(min.x, min.y, max.z);
    const glm::dvec3 p5(max.x, min.y, max.z);
    const glm::dvec3& p6 = max;
    const glm::dvec3 p7(min.x, max.y, max.z);

    Beam(p0, p1, color, time);
    Beam(p1, p2, color, time);
    Beam(p2, p3, color, time);
    Beam(p3, p0, color, time);

    Beam(p4, p5, color, time);
    Beam(p5, p6, color, time);
    Beam(p6, p7, color, time);
    Beam(p7, p4, color, time);

    Beam(p0, p4, color, time);
    Beam(p1, p5, color, time);
    Beam(p2, p6, color, time);
    Beam(p3, p7, color, time);
}

void game::World::Effect(const std::string& name, const glm::dvec3& pos, const glm::vec3& dir)
{
    auto msg = BeginLocalMsg(pos, 400.0f, net::MSG_FX);
    msg.Write(net::ModelName(name));
    net::WriteFarPosition(msg, pos);
    msg.Write<net::DirQ>(dir.x);
    msg.Write<net::DirQ>(dir.y);
    msg.Write<net::DirQ>(dir.z);
}

void game::World::SendChat(const std::string& text)
{
    auto msg = BeginMsg(net::MSG_CHAT);
    msg.Write(net::ChatMessage(text));
}

void game::World::CreateItemPickup(const glm::dvec3& position, std::shared_ptr<ItemInstance> item, int64_t despawn_time,
                                   int64_t respawn_time, size_t ammo_count)
{
    auto ground_pos = GetGroundPosition(position);
    if (respawn_time == 0)
    {
        ground_pos.z += RandomFloat(-0.1f, 0.1f);
    }

    MarkerInfo marker_info{};
    marker_info.position = ground_pos;
    marker_info.type = MARKER_PICKUP;
    marker_info.color = 0xFFFFFF;
    marker_info.model = item->def->model_name;

    auto& marker = Spawn<Marker>(marker_info);
    marker.SetUseTarget(
        "sebrat ^ccc" + item->def->displayname,
        [](PlayerCharacter& character, UseTargetQueryResult& res) {
            res.enabled = true;
            res.delay = 0.1f;
            res.error_text = nullptr;
            return true;
        },
        [this, ground_pos, item, despawn_time, respawn_time, ammo_count, &marker](PlayerCharacter& character) {
            auto player = character.GetPlayer();
            if (!player)
                return;

            character.GiveItem(item);

            if (ammo_count > 0)
            {
                character.GiveAmmo(item->def->ammo_type, ammo_count);
            }

            character.PlaySound("pickup_ammo");

            player->SendChat("sebrals ^ccc" + item->def->displayname);
            marker.SetUseable(false);
            marker.Remove();

            if (respawn_time > 0)
            {
                Schedule(respawn_time, [this, ground_pos, item_name = item->def->GetAssetName(), despawn_time,
                                        respawn_time, ammo_count] {
                    CreateItemPickup(ground_pos, std::make_shared<ItemInstance>(item_name), despawn_time, respawn_time,
                                     ammo_count);
                });
            }
        });

    if (despawn_time > 0)
    {
        marker.Schedule(despawn_time, [&marker]{
            marker.Remove();
        });
    }
}

static std::string_view GetCashModel(int64_t amount)
{
    if (amount >= 5000'00)
        return "cash5000";
    else if (amount >= 2000'00)
        return "cash2000";
    else if (amount >= 1000'00)
        return "cash1000";
    else if (amount >= 500'00)
        return "cash500";
    else if (amount >= 200'00)
        return "cash200";
    else
        return "cash100";
}

void game::World::CreateCashPickup(const glm::dvec3& position, int64_t amount, int64_t despawn_time,
                                   int64_t respawn_time)
{
    auto ground_pos = GetGroundPosition(position);
    if (respawn_time == 0)
    {
        ground_pos.z += RandomFloat(-0.1f, 0.1f);
    }

    MarkerInfo marker_info{};
    marker_info.position = ground_pos;
    marker_info.type = MARKER_PICKUP;
    marker_info.color = 0xFFFFFF;
    marker_info.model = GetCashModel(amount);

    auto& marker = Spawn<Marker>(marker_info);
    marker.SetUseTarget(
        "sebrat " COL_MONEY + FormatBalance(amount),
        [](PlayerCharacter& character, UseTargetQueryResult& res) {
            res.enabled = true;
            res.delay = 0.01f;
            res.error_text = nullptr;
            return true;
        },
        [this, ground_pos, amount, despawn_time, respawn_time, &marker](PlayerCharacter& character) {
            auto player = character.GetPlayer();
            if (!player)
                return;

            if (!player->ChangeBalance(amount, "hotovost"))
                return;

            character.PlaySound("pickup_cash");

            marker.SetUseable(false);
            marker.Remove();

            if (respawn_time > 0)
            {
                Schedule(respawn_time, [this, ground_pos, amount, despawn_time, respawn_time] {
                    CreateCashPickup(ground_pos, amount, despawn_time, respawn_time);
                });
            }
        });

    if (despawn_time > 0)
    {
        marker.Schedule(despawn_time, [&marker] { marker.Remove(); });
    }
}

void game::World::RequestChunkArea(const glm::dvec3& center, float radius)
{
    if (!proc_)
        return; // not procedural world

    proc_->requested_areas.emplace_back(center, radius);
}

float game::World::GetTerrainHeight(const glm::dvec3& pos)
{
    if (!proc_)
        return 0.0f;

    return proc_->terrain_sampler.Get(pos);
}

glm::dvec3 game::World::GetTerrainPos(const glm::dvec3& pos)
{
    return glm::dvec3(glm::dvec2(pos), GetTerrainHeight(pos) + pos.z);
}

const mg::MapLayoutChunk* game::World::GetChunkLayout(const glm::ivec2 coord) const
{
    if (!proc_)
        return nullptr;

    return proc_->chunkizer.GetChunkLayout(coord);
}

void game::World::GetChunkParams(mg::ChunkParams& params)
{
    if (!proc_)
        return;

    auto map_chunk = proc_->chunkizer.GetChunkLayout(params.coord);
    if (map_chunk)
    {
        // encode and decode to ensure the same quantization as when sending over net
        auto& buf = proc_->chunk_layout_buffer;
        params.layout = mg::ReencodeMapLayoutChunk(buf, *map_chunk, *proc_->res);
        params.hash = FNV1a(buf.data(), buf.size()); // to detect layout changes from cache
    }
    else
    {
        params.hash = FNV1a(nullptr, 0);
    }
}

void game::World::PregenerateAllChunks()
{
    if (!proc_)
        return;

    proc_->chunk_manager.PregenerateAllChunks();
}

static void ApplyCrashDamage(collision::ObjectCallback& obj_cb, collision::ObjectCallback* other_obj_cb, float impulse,
                             const glm::vec3& normal, const glm::vec3& velocity)
{
    if (glm::length(impulse) < 1000.0f)
        return;

    if (normal.z < -0.707f)
        return;

    // float velocity_magnitude = glm::length(velocity);
    float dmg = glm::mix(10.0f, 100.0f, impulse * 0.0001f);

    // if (dmg < 10.0f)
    //     return;

    game::DamageInfo damage{};
    damage.type = game::DAMAGE_CRASH;
    damage.impulse = impulse;
    damage.inflictor = other_obj_cb ? other_obj_cb->GetResponsibleCharacter() : nullptr;
    damage.damage = dmg;

    if (damage.inflictor)
    {
        obj_cb.ReceiveDamage(damage);
    }
}

void game::World::InitProcComponent(const WorldInfo& world_info)
{
    std::cout << "loading proc map: " << world_info.mapname << std::endl;

    auto res = assets::AssetManager::GetInstance().Get<mg::ResourceSet>("resources");
    auto map = mg::LoadMapLayout("data/" + world_info.mapname + ".mapl", *res);
    
    proc_.emplace(res, std::move(map), *this);

    std::cout << "proc map loaded: " << world_info.mapname << std::endl;

    // init locations
    for (const auto& mgloc : proc_->map.locations)
    {
        auto& loc_type = res->GetLocationTypes().GetByIndex(mgloc.loc_id);
        locations_[loc_type.name].emplace_back(FarTransform::FromFarMatrix(mgloc.trans));
    }
}

void game::World::HandleContacts()
{
    auto& bt_world = GetBtWorld();
    int numManifolds = bt_world.getDispatcher()->getNumManifolds();

    // destructibles
    static std::vector<net::ObjNum> to_destroy;
    to_destroy.clear();

    auto ProcessContact = [&](btRigidBody* body, btRigidBody* other_body, const btVector3& pos, const btVector3& normal,
                              float impulse) {
        collision::ObjectType type;
        collision::ObjectFlags flags;
        collision::ObjectCallback* cb;
        collision::GetObjectInfo(body, type, flags, cb);

        if (cb && (flags & collision::OF_NOTIFY_CONTACT))
        {
            
            collision::ContactInfo info{};
            info.pos = glm::vec3(pos.x(), pos.y(), pos.z());
            info.normal = glm::vec3(normal.x(), normal.y(), normal.z());
            info.impulse = impulse;
            info.other_cb = collision::GetObjectCallback(other_body);
            // info.other_velocity = glm::vec3(ov.x(), ov.y(), ov.z());
            cb->OnContact(info);
        }
        
        if (cb && (flags & collision::OF_CRASH_DAMAGE))
        {
            auto ov = other_body->getLinearVelocity();
            auto other_obj_cb = collision::GetObjectCallback(other_body);
            ApplyCrashDamage(*cb, other_obj_cb, impulse, glm::normalize(glm::vec3(normal.x(), normal.y(), normal.z())),
                             glm::vec3(ov.x(), ov.y(), ov.z()));
        }

        if (type == collision::OT_MAP_OBJECT && (flags & collision::OF_DESTRUCTIBLE))
        {
            collision::ObjectType other_type;
            collision::ObjectFlags other_flags;
            collision::ObjectCallback* other_cb;
            collision::GetObjectInfo(other_body, other_type, other_flags, other_cb);

            if ((other_flags & collision::OF_DESTRUCTING) == 0)
                return;

            auto col = dynamic_cast<MapObjectCollision*>(cb);
            if (!col)
                return;

            if (impulse > col->GetDestroyThreshold())
            {
                to_destroy.push_back(col->GetNum());
                other_body->applyCentralImpulse(-normal * impulse * 0.5f);
            }

            return;
        }
    };

    // std::cout << "Checking " << numManifolds << " manifolds for destructible collisions..." << std::endl;
    for (int i = 0; i < numManifolds; i++)
    {
        btPersistentManifold* contactManifold = bt_world.getDispatcher()->getManifoldByIndexInternal(i);

        btRigidBody* body0 = const_cast<btRigidBody*>(static_cast<const btRigidBody*>(contactManifold->getBody0()));
        btRigidBody* body1 = const_cast<btRigidBody*>(static_cast<const btRigidBody*>(contactManifold->getBody1()));

        for (int j = 0; j < contactManifold->getNumContacts(); j++)
        {
            btManifoldPoint& pt = contactManifold->getContactPoint(j);
            ProcessContact(body0, body1, pt.m_localPointA, -pt.m_normalWorldOnB, pt.getAppliedImpulse());
            ProcessContact(body1, body0, pt.m_localPointB, pt.m_normalWorldOnB, pt.getAppliedImpulse());
        }
    }

    MapObjectBreakInfo break_info{}; // TODO: some impulse??

    // destroy objs outside the loop to avoid corruption of the manifold list
    for (auto objnum : to_destroy)
    {
        DestroyObject(objnum, break_info);
    }
}

void game::World::DestroyObject(net::ObjNum objnum, const MapObjectBreakInfo& info)
{
    if (destroyed_objs_.contains(objnum))
        return;

    SendObjDestroyedMsg(objnum);
    destroyed_objs_.insert(objnum);

    auto col = map_ ? map_->DestroyObj(objnum, info) : proc_ ? proc_->chunk_manager.DestroyObj(objnum, info) : nullptr;
    if (col)
    {
        DestructibleDestroyed(objnum, std::move(col));
    }
}

void game::World::SendObjDestroyedMsg(net::ObjNum objnum)
{
    auto msg = BeginMsg(net::MSG_OBJDESTROY);
    msg.Write(objnum);
}

void game::World::SendObjRespawnedMsg(net::ObjNum objnum)
{
    auto msg = BeginMsg(net::MSG_OBJRESPAWN);
    msg.Write(objnum);
}

static bool IsMeOrMyRideOrOtherPassengerOfMyRide(const game::HumanCharacter* me, const btCollisionObject* obj)
{
    if (!me) // i am not
        return false;

    // is me?
    auto obj_cb = collision::GetObjectCallback(obj);
    if (!obj_cb)
        return false; // is nothing

    if (obj_cb == me)
        return true; // its me

    auto my_ride = me->GetRideable();
    if (!my_ride)
        return false; // im not riding anything

    // is my ride?
    if (&my_ride->GetEntity() == obj_cb)
        return true; // yes

    // is other passenger?
    auto character = dynamic_cast<game::HumanCharacter*>(obj_cb);
    if (!character)
        return false; // is not even human

    return character->GetRideable() == my_ride;
}

struct NotMeNotMyRideAndNotOtherPassengersOfMyRideClosestRayResultCallback : public btCollisionWorld::ClosestRayResultCallback
{
    using Super = ClosestRayResultCallback;

    NotMeNotMyRideAndNotOtherPassengersOfMyRideClosestRayResultCallback(const btVector3& rayFromWorld,
                                                                        const btVector3& rayToWorld)
        : ClosestRayResultCallback(rayFromWorld, rayToWorld)
    {
    }

    game::HumanCharacter* me = nullptr;
    int triangle_idx = -1;
    int subshape_idx = -1;

    virtual btScalar addSingleResult(btCollisionWorld::LocalRayResult& rayResult, bool normalInWorldSpace) override
    {
        if (IsMeOrMyRideOrOtherPassengerOfMyRide(me, rayResult.m_collisionObject))
            return rayResult.m_hitFraction;
               
        if (rayResult.m_localShapeInfo)
        {
            triangle_idx = rayResult.m_localShapeInfo->m_triangleIndex;
            subshape_idx = rayResult.m_localShapeInfo->m_shapePart;
        }

        return Super::addSingleResult(rayResult, normalInWorldSpace);
    }
};

const btCollisionObject* game::World::TraceBulletInternal(const glm::dvec3& start, const glm::dvec3& end,
                                                          game::HumanCharacter* shooter, glm::dvec3& out_hit_pos,
                                                          glm::vec3* out_hit_normal,
                                                          collision::Material* out_hit_material)
{
    btVector3 bt_start(start.x, start.y, start.z);
    btVector3 bt_end(end.x, end.y, end.z);

    // find hitbone targets first
    btCollisionWorld::AllHitsRayResultCallback hitbone_cb(bt_start, bt_end);
    hitbone_cb.m_collisionFilterGroup = collision::OG_PROJECTILE;
    hitbone_cb.m_collisionFilterMask = collision::OG_HITBONES_PROXY;
    GetBtWorld().rayTest(bt_start, bt_end, hitbone_cb);

    for (size_t i = 0; i < hitbone_cb.m_collisionObjects.size(); ++i)
    {
        auto col_obj = hitbone_cb.m_collisionObjects[i];
        auto obj_cb = collision::GetObjectCallback(col_obj);
        if (!obj_cb)
            continue;

        obj_cb->ActivateHitBones();
    }

    NotMeNotMyRideAndNotOtherPassengersOfMyRideClosestRayResultCallback cb(bt_start, bt_end);
    cb.m_collisionFilterGroup = collision::OG_PROJECTILE;
    cb.m_collisionFilterMask = ~collision::OG_HITBONES_PROXY;
    cb.me = shooter;
    GetBtWorld().rayTest(bt_start, bt_end, cb);

    if (!cb.hasHit())
        return nullptr;

    out_hit_pos = glm::dvec3(cb.m_hitPointWorld.x(), cb.m_hitPointWorld.y(), cb.m_hitPointWorld.z());
    
    if (out_hit_normal)
    {
        *out_hit_normal = glm::vec3(cb.m_hitNormalWorld.x(), cb.m_hitNormalWorld.y(), cb.m_hitNormalWorld.z());
    }

    // get material
    if (out_hit_material)
    {
        *out_hit_material = collision::PM_STONE;
        auto shape = cb.m_collisionObject->getCollisionShape();
        if (shape)
        {
            *out_hit_material = collision::GetShapeMaterial(*shape);
            auto shape_info = collision::GetShapeInfo(*shape);

            if (shape_info)
            {
                // try to get triangle material
                // TODO: this is not working for compound :///// but all are wood anyways :))))
                if (cb.triangle_idx >= 0 && cb.triangle_idx < shape_info->submaterials.size())
                {
                    *out_hit_material = shape_info->submaterials[cb.triangle_idx];
                }
            }
        }
    }

    return cb.m_collisionObject;
}

glm::dvec3 game::World::GetGroundPosition(const glm::dvec3& pos)
{
    btVector3 bt_from(pos.x, pos.y, pos.z + 1.0);
    btVector3 bt_to(pos.x, pos.y, pos.z - 5.0);


    btCollisionWorld::ClosestRayResultCallback cb(bt_from, bt_to);
    cb.m_collisionFilterGroup = collision::OG_DEFAULT;
    cb.m_collisionFilterMask = collision::OG_STATIC;

    GetBtWorld().rayTest(bt_from, bt_to, cb);

    if (!cb.hasHit())
    {
        return pos;
    }

    return glm::dvec3(cb.m_hitPointWorld.x(), cb.m_hitPointWorld.y(), cb.m_hitPointWorld.z());
}

void game::World::UpdateChunks()
{
    if (!proc_)
        return;

    auto& chunk_manager = proc_->chunk_manager;
    auto& requested_areas = proc_->requested_areas;

    chunk_manager.BeginFrame(time_ms_);
    for (const auto& [center, radius] : requested_areas)
    {
        auto radius_d = static_cast<double>(radius);
        chunk_manager.RequestArea(center, {&radius_d, 1});
    }
    chunk_manager.EndFrame();

    requested_areas.clear();
}

void game::World::DrawRoadGraphBeams()
{
    auto graph = GetRoadGraph();
    if (!graph)
        return;

    for (const auto& node : graph->nodes)
    {
        for (uint32_t i = 0; i < node.edges_count; i++)
        {
            const auto& edge = graph->edges[i + node.edges_start];
            const auto& to_node = graph->nodes[edge.node_idx];

            Beam(node.position, to_node.position, 0x00FF00, 0.1f);

            auto dir = glm::normalize(to_node.position - node.position);
            auto right = glm::cross(dir, glm::dvec3(0.0, 0.0, 1.0));

            auto arrow_base = to_node.position - dir * 0.5;
            Beam(arrow_base + right * 0.2, to_node.position, 0x00FF00, 0.1f);
            Beam(arrow_base - right * 0.2, to_node.position, 0x00FF00, 0.1f);
        }
    }
}

game::ProceduralWorldComponent::ProceduralWorldComponent(std::shared_ptr<const mg::ResourceSet> res,
                                                         mg::MapLayout&& map, World& world)
    : res(std::move(res)), map(std::move(map)), chunk_manager(this->res, this->map.cfg, world),
      terrain_sampler(this->map.cfg)
{
    // gen paths
    mg::PathGenerator path_gen(*this->res);
    std::cout << "generating paths..." << std::endl;
    path_gen.Generate(this->map.nodes);
    const auto& jp = path_gen.GetPathSet();

    // chunkize map & paths
    std::cout << "chunkizing map..." << std::endl;
    chunkizer.Chunkize(*this->res, this->map, jp);

    // gen graph
    std::cout << "generating graph..." << std::endl;
    graph = mg::GenerateGraph(*this->res, jp);
}
