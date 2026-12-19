#include "openworld.hpp"

#include <iostream>
#include <cassert>

#include "assets/asset_manager.hpp"
#include "player.hpp"
#include "vehicle.hpp"
#include "player_character.hpp"
#include "npc_character.hpp"
#include "drivable_vehicle.hpp"
#include "destroyed_object.hpp"
#include "marker.hpp"
#include "tuning_world.hpp"
#include "game.hpp"
#include "cow.hpp"
#include "utils/random.hpp"
#include "server/server_cfg.hpp"
#include "utils/cvars.hpp"

// physics
CVAR(std::string, ow_broadphase, CV_CONST, "Dbvt");

CVAR(float, ow_aabb_min_x, CV_CONST, 0.0f);
CVAR(float, ow_aabb_min_y, CV_CONST, 0.0f);
CVAR(float, ow_aabb_min_z, CV_CONST, 0.0f);

CVAR(float, ow_aabb_max_x, CV_CONST, 0.0f);
CVAR(float, ow_aabb_max_y, CV_CONST, 0.0f);
CVAR(float, ow_aabb_max_z, CV_CONST, 0.0f);

// vehicles
CVAR(size_t, ow_vehicle_count, CV_NONE, 10);
CVAR(size_t, ow_vehicle_row_length, CV_NONE, 20);
CVAR(float, ow_vehicle_distance_x, CV_NONE, 4.0f);
CVAR(float, ow_vehicle_distance_y, CV_NONE, 7.0f);
CVAR(size_t, ow_vehicle_spawn_interval, CV_NONE, 160);

// npcs
CVAR(size_t, ow_npc_count, CV_NONE, 50, 0, 10000);
CVAR(size_t, ow_npc_spawn_time_fast, CV_NONE, 80);
CVAR(size_t, ow_npc_spawn_time_slow_min, CV_NONE, 2000);
CVAR(size_t, ow_npc_spawn_time_slow_max, CV_NONE, 10000);

CVAR(size_t, ow_npc_abandoned_vehicle_despawn_time, CV_NONE, 300000);
CVAR(size_t, ow_npc_boredom_death_time, CV_NONE, 300000);
CVAR(size_t, ow_npc_dead_despawn_time, CV_NONE, 15000);

CVAR(float, ow_npc_driver_armed_chance, CV_NONE, 0.4f, 0.0f, 1.0f);
CVAR(float, ow_npc_passenger_chance, CV_NONE, 0.3f, 0.0f, 1.0f);
CVAR(float, ow_npc_passenger_armed_chance, CV_NONE, 0.8f, 0.0f, 1.0f);

CVAR(uint8_t, ow_legacy_map, CV_NONE, 0, 0, 1);
CVAR(std::string, ow_map_layout, CV_NONE, "default", 0, 32);

CVAR(uint8_t, ow_pregen, CV_NONE, 0, 0, 1);

static const char* GetRandomCarModel()
{
    struct CarModelEntry
    {
        float weight;
        const char* model;
    };

    static const std::vector<CarModelEntry> entries = {
        {1.0f, "pickup_hd"},  
        {1.0f, "passat"}, 
        {1.0f, "twingo"},
        {1.0f, "polskifiat"}, 
        {1.0f, "fusion"}, 
        {0.5f, "m235i"}, 
        {0.15f, "trm4000"},
        {0.5f, "avia"},   
    };

    float total_weight = 0.0f;
    for (const auto& entry : entries)
    {
        total_weight += entry.weight;
    }

    float random_w = RandomFloat(0.0f, total_weight);

    for (const auto& entry : entries)
    {
        if (random_w <= entry.weight)
        {
            return entry.model;
        }

        random_w -= entry.weight;
    }

    return entries.back().model;
}

static glm::vec3 GetRandomColor()
{
    glm::vec3 color;
    // shittiest way to do it
    for (int i = 0; i < 3; ++i)
    {
        net::ColorQ qcol;
        qcol.value = rand() % 256;
        color[i] = qcol.Decode();
    }

    return color;
}

static uint32_t GetRandomColor24()
{
    uint8_t r,g,b;
    r = rand() % 256;
    g = rand() % 256;
    b = rand() % 256;
    return (b << 16) | (g << 8) | r;
}

static collision::DynamicsWorldInfo GetOpenWorldDynamicsInfo()
{
    collision::DynamicsWorldInfo info{};
    info.broadphase = ow_broadphase.Get();
    info.bounds_min = glm::vec3(ow_aabb_min_x.Get(), ow_aabb_min_y.Get(), ow_aabb_min_z.Get());
    info.bounds_max = glm::vec3(ow_aabb_max_x.Get(), ow_aabb_max_y.Get(), ow_aabb_max_z.Get());
    return info;
}

static game::WorldInfo GetOpenWorldInfo()
{
    game::WorldInfo info{};
    
    if (ow_legacy_map.Get())
    {
        info.type = game::WORLD_TYPE_MAP;
        info.mapname = "openworld";
    }
    else
    {
        info.type = game::WORLD_TYPE_PROCEDURAL;
        info.mapname = ow_map_layout.Get();
    }
    
    return info;
}

std::string GetSpzText(size_t num)
{
    num %= 900000;
    num += 100000;

    auto num_str = std::to_string(num);
    return num_str.substr(0, 1) + "F" + num_str.substr(1, 5);
}

game::OpenWorld::OpenWorld(Game& game) : EnterableWorld(GetOpenWorldDynamicsInfo(), GetOpenWorldInfo()), game_(game)
{
    if (ow_pregen.Get())
    {
        PregenerateAllChunks();
    }

    CreateSpawnpoints();

    // initial twingo
    VehicleSpawnInfo twingo_info{};
    twingo_info.tuning.model = "twingo";
    twingo_info.tuning.parts["primarycolor"] = "orange";
    // twingo_tuning.primary_color = 0x0077FF;
    // twingo_tuning.wheels_idx = 1; // enkei
    // twingo_tuning.wheel_color = 0x00FF00;
    twingo_info.position = GetTerrainPos(glm::vec3{110.0f, 100.0f, 5.0f});

    auto& veh = Spawn<game::DrivableVehicle>(twingo_info);

    for (size_t i = 0; i < ow_vehicle_count.Get(); ++i)
    {
        Schedule(i * ow_vehicle_spawn_interval.Get(), [this, i] {
            size_t col = i % ow_vehicle_row_length.Get();
            size_t row = i / ow_vehicle_row_length.Get();
            glm::vec3 pos(62.0f + static_cast<float>(col) * ow_vehicle_distance_x.Get(),
                          165.0f + static_cast<float>(row) * ow_vehicle_distance_y.Get(), 4.0f);

            SpawnRandomVehicle(GetTerrainPos(pos), 0.0f);
        });
    }

    for (auto locs = GetLocations("tuning"); const auto& loc : locs)
    {
        CreateTuningGarage(loc.position, glm::eulerAngles(loc.rotation).z);
    }

    CreatePermaItemPickups("airrifle");
    CreatePermaItemPickups("airsniper");
    CreatePermaItemPickups("ak47");
    CreatePermaItemPickups("uzi");
    CreatePermaItemPickups("panzerschreck");

    SpawnNpcs();
    SpawnParkedVehicles();

    // cow
    auto& cow = Spawn<Cow>(glm::vec3(0.0f, 0.0f, 2.0f), 0.0f);
    cow.SetNametag("no ty krávo");

    // hit target npc
    auto& npc = SpawnRandomNpc();
    npc.SetPosition({90.0f, 100.0f, 5.0f});
    npc.SetWeapon(std::make_shared<ItemInstance>("ak47"));

    // hit target npc 2
    auto& npc2 = SpawnRandomNpc();
    npc2.SetPosition({80.0f, 100.0f, 5.0f});
    npc2.SetWeapon(std::make_shared<ItemInstance>("airsniper"));

    // hit target npc 3
    auto& npc3 = SpawnRandomNpc();
    npc3.SetPosition({70.0f, 100.0f, 5.0f});
    npc3.SetWeapon(std::make_shared<ItemInstance>("panzerschreck"));
}

void game::OpenWorld::Update(int64_t delta_time)
{
    Super::Update(delta_time);
}

void game::OpenWorld::PlayerInput(Player& player, PlayerInputType type, bool enabled)
{
    if (type == IN_DEBUG2 && enabled)
    {
        RecoverPlayer(player);
        return;
    }

    Super::PlayerInput(player, type, enabled);
}

glm::dvec3 game::OpenWorld::GetSpawnPoint()
{
    if (spawnpoints_.empty())
        return glm::dvec3(0.0);

    return spawnpoints_[rand() % spawnpoints_.size()];
}

void game::OpenWorld::CreateSpawnpoints()
{
    auto spawnlocs = GetLocations("spawn");
    if (spawnlocs.empty())
    {
        spawnpoints_.push_back(GetTerrainPos(glm::dvec3(100.0, 100.0, 1.0)));
        return;
    }

    for (const auto& loc : spawnlocs)
    {
        spawnpoints_.push_back(loc.position + glm::dvec3(0.0, 0.0, 1.5));
    }
}

void game::OpenWorld::SpawnNpcs()
{
    const size_t max_npcs = ow_npc_count.Get();

    int64_t next_spawn_after = 10000;

    if (num_npcs_ < max_npcs)
    {
        SpawnNpcVehicleWithPassengers();

        if (num_npcs_ < (max_npcs * 3 / 4))
        {
            next_spawn_after = ow_npc_spawn_time_fast.Get();
        }
        else
        {
            next_spawn_after = RandomInt(ow_npc_spawn_time_slow_min.Get(), ow_npc_spawn_time_slow_max.Get());
        }
    }

    Schedule(next_spawn_after, [this]{
        SpawnNpcs();
    });
}

static void CheckVehicleAbandonment(game::DrivableVehicle& vehicle)
{
    if (vehicle.IsAbandoned(ow_npc_abandoned_vehicle_despawn_time.Get()))
    {
        vehicle.Remove();
    }
    else
    {
        vehicle.Schedule(RandomInt(5000, 10000), [&vehicle]{
            CheckVehicleAbandonment(vehicle);
        });
    }
}

game::DrivableVehicle& game::OpenWorld::SpawnRandomVehicle(const glm::dvec3& pos, float yaw, bool auto_despawn)
{
    VehicleSpawnInfo vehicle_info;
    vehicle_info.tuning.model = GetRandomCarModel();
    vehicle_info.position = pos;
    vehicle_info.yaw = yaw;
    // tuning.primary_color = GetRandomColor24();

    auto& vehicle = Spawn<game::DrivableVehicle>(vehicle_info);
    // vehicle.SetNametag("bot (" + std::to_string(vehicle.GetEntNum()) + ")");

    auto& tuning = vehicle_info.tuning;
    auto& tuning_list = vehicle.GetTuningList();

    // make random tuning 
    std::vector<std::string> suitable_part_ids;
    for (const auto& group : tuning_list->groups)
    {
        suitable_part_ids.clear();

        bool add_nonstock = rand() % 100 < 3;

        for (const auto& part : group.parts)
        {
            if (part.second.stock || (add_nonstock && !part.second.reserved))
                suitable_part_ids.push_back(part.first);
        }
        
        if (suitable_part_ids.empty())
            continue;

        size_t random_part = rand() % suitable_part_ids.size();
        tuning.parts[group.id] = suitable_part_ids[random_part];
    }

    // auto& colors = tuning_list->groups[0].parts;

    // size_t random_color = rand() % colors.size();

    // auto item = colors.begin();
    // std::advance( item, random_color);

    // tuning.parts["primarycolor"] = item->second.id;

    tuning.spz = GetSpzText(last_spz_++);

    vehicle.SetTuning(tuning);

    if (auto_despawn)
    {
        CheckVehicleAbandonment(vehicle);
    }

    return vehicle;
}

static void CheckNpcBoredom(game::NpcCharacter& npc)
{
    if (!npc.IsAlive())
        return;

    if (npc.IsBored(ow_npc_boredom_death_time.Get()))
    {
        npc.Die();
    }
    else
    {
        npc.Schedule(RandomInt(5000, 10000) + 10000, [&npc]{
            CheckNpcBoredom(npc);
        });
    }
}

game::NpcCharacter& game::OpenWorld::SpawnRandomNpc()
{
    HumanCharacterTuning npc_tuning;
    npc_tuning.clothes.push_back({ "tshirt", GetRandomColor24() });
    npc_tuning.clothes.push_back({ "shorts", GetRandomColor24() });

    auto& npc = Spawn<NpcCharacter>(npc_tuning);

    npc.SetOnDeath([this, &npc] {
        npc.Schedule(ow_npc_dead_despawn_time.Get(), [&npc]{
            npc.Remove();
        });

        if (num_npcs_ > 0)
        {
            --num_npcs_;
        }
    });

    npc.Schedule(1000, [&npc]{
        CheckNpcBoredom(npc);
    });

    npc.SetMoney(static_cast<int64_t>(RandomFloat(0.0f, 6000.0f)) * 100);

    ++num_npcs_;

    return npc;
}

static std::tuple<glm::vec3, float> GetRandomNodeAndRotation(const assets::Graph& graph)
{
    size_t node_idx = rand() % graph.nodes.size();
    const auto& node = graph.nodes[node_idx];

    const auto& edge = graph.edges[rand() % node.edges_count];
    const auto& nb = graph.nodes[edge.node_idx];

    auto dir = node.position - nb.position;
    float yaw = glm::atan(-dir.x, dir.y);

    return std::make_tuple(node.position, yaw);
}

void game::OpenWorld::SpawnNpcVehicleWithPassengers()
{
    auto roads = GetRoadGraph();

    if (!roads || roads->nodes.empty())
    {
        throw std::runtime_error("SpawnNpcVehicleWithPassengers: no roads graph in map or empty");
    }

    auto [pos, yaw] = GetRandomNodeAndRotation(*roads);
    pos.z += 1.0f;
    auto& vehicle = SpawnRandomVehicle(pos, yaw, true);

    auto& driver = SpawnRandomNpc();
    driver.Ride(&vehicle, 0);

    bool has_armed_passenger = false;
    if (Chance(ow_npc_passenger_chance.Get()))
    {
        auto& passenger = SpawnRandomNpc();
        passenger.Ride(&vehicle, 1);

        if (Chance(ow_npc_passenger_armed_chance.Get()))
        {
            passenger.SetWeapon(std::make_shared<ItemInstance>(
                Chance(0.1f) ? "panzerschreck" : (Chance(0.4f) ? "ak47" : (Chance(0.5f) ? "uzi" : "airsniper"))));
        
            has_armed_passenger = true;
        }
    }

    if (has_armed_passenger || Chance(ow_npc_driver_armed_chance.Get()))
    {
        driver.SetWeapon(std::make_shared<ItemInstance>("uzi"));
    }

}

void game::OpenWorld::CreateTuningGarage(const glm::dvec3& position, float yaw)
{
    auto garage = std::make_shared<TuningWorld>(game_, *this, position, yaw, "garage");
    game_.AddWorld(garage.get());

    MarkerInfo marker_info{};
    marker_info.position = position;
    marker_info.type = MARKER_VEHICLE;
    marker_info.color = 0x884400;
    marker_info.model = "marker_tuning";

    auto& marker = Spawn<Marker>(marker_info);
    marker.SetUseTarget("vject do tunírny", 
        [garage](PlayerCharacter& character, UseTargetQueryResult& res) {
            
            auto player = character.GetPlayer();          
            auto vehicle = character.GetVehicle();
            
            if (!vehicle)
            {
                res.enabled = false;
                res.error_text = "nemáš vehikl";
                return true;
            }

            if (vehicle->GetPassenger(0) != &character)
            {
                return false; // not driver
            }

            if (garage->IsOccupied())
            {
                res.enabled = false;
                res.error_text = "někdo tam už oxiduje";
                return true;
            }

            res.enabled = true;
            res.error_text = nullptr;
            res.delay = 0.2f;
            return true;
        },
        [this, garage, &marker](PlayerCharacter& character) {
            auto player = character.GetPlayer();
            game_.MovePlayerToWorld(*player, *garage, true, glm::vec3(0.0f), 0.0f);
            marker.SetNametag(player->GetName());
        }
    );

    garage->SetOnExit([&marker]() {
        marker.SetNametag(std::string());
    });
}

void game::OpenWorld::CreatePermaItemPickups(const std::string& item_name)
{
    for (auto locs = GetLocations("pickup_" + item_name); const auto& loc : locs)
    {
        CreatePermaItemPickup(loc.position, item_name);
    }

#ifndef NDEBUG
    for (auto locs = GetLocations("pickup_" + item_name + "_debug"); const auto& loc : locs)
    {
        CreatePermaItemPickup(loc.position, item_name);
    }
#endif
}

void game::OpenWorld::CreatePermaItemPickup(const glm::dvec3& position, const std::string& item_name)
{
    auto item_def = assets::AssetManager::GetInstance().Get<assets::Item>(item_name);
    CreateItemPickup(position, std::make_shared<ItemInstance>(item_def), 0, 5000, item_def->clip_size * 15);
}

void game::OpenWorld::RecoverPlayer(Player& player)
{
    auto character = GetPlayerCharacter(player);
    if (!character)
        return;

    auto vehicle = character->GetVehicle();

    if (!vehicle)
    {
        auto pos = character->GetRoot().GetGlobalPosition();
        glm::dvec3 recovery;
        if (GetRecoveryPosition(pos, recovery))
        {
            character->SetPosition(recovery);
        }
        else
        {
            player.SendChat("nejsi pod zemí");
        }
        return;
    }

    if (vehicle->GetPassenger(0) != character)
        return; // not driver

    auto pos = vehicle->GetRoot().GetGlobalPosition();
    glm::dvec3 recovery;
    if (GetRecoveryPosition(pos, recovery))
    {
        vehicle->SetPosition(recovery);
    }
    else
    {
        player.SendChat("nejsi pod zemí");
    }
}

static bool RecoveryRaycast(btCollisionWorld& bt_world, const glm::vec3& pos, glm::vec3& hit)
{
    btVector3 bt_from(pos.x, pos.y, 100.0f);
    btVector3 bt_to(pos.x, pos.y, -100.0f);
    btCollisionWorld::ClosestRayResultCallback cb(bt_from, bt_to);
    bt_world.rayTest(bt_from, bt_to, cb);

    if (!cb.hasHit())
        return false;

    hit = glm::vec3(cb.m_hitPointWorld.x(), cb.m_hitPointWorld.y(), cb.m_hitPointWorld.z());
    return true;
}

bool game::OpenWorld::GetRecoveryPosition(const glm::dvec3& current, glm::dvec3& recovery)
{
    glm::vec3 start = current;
    //start = glm::max(start, glm::vec3(-2500.0f, -2500.0f, -1000.0f));
    //start = glm::min(start, glm::vec3(3400.0f, 3100.0f, 1000.0f));

    recovery = GetTerrainPos(start);

    //if (!RecoveryRaycast(GetBtWorld(), start, recovery))
    //{
    //    recovery = glm::vec3(0.0f, 0.0f, 5.0f);
    //    return true;

    //}

    if (recovery.z - 5.0f < current.z)
    {
        return false; // already above ground
    }

    recovery.z += 5.0f;
    return true;
}

void game::OpenWorld::SpawnParkedVehicles()
{
    if (parking_spots_.empty())
    {
        // init parking spots
        auto locs = GetLocations("parking");
        parking_spots_.resize(locs.size());
        for (uint32_t i = 0; i < locs.size(); ++i)
        {
            auto& parking_spot = parking_spots_[i];
            parking_spot.pos = locs[i].position;
            auto euler_angles = glm::eulerAngles(locs[i].rotation);
            parking_spot.yaw = euler_angles.z;
            parking_spot.reserved_until = 0;
        }

        if (parking_spots_.empty())
        {
            // no parking spots :(
            return;
        }

        max_pakred_vehicles_ = static_cast<uint32_t>(parking_spots_.size() / 2);
    }

    available_parking_spots_.clear();
    auto time = GetTime();
    for (uint32_t i = 0; i < parking_spots_.size(); ++i)
    {
        if (parking_spots_[i].reserved_until <= time)
        {
            available_parking_spots_.push_back(i);
        }
    }

    auto occupited_spots = static_cast<uint32_t>(parking_spots_.size() - available_parking_spots_.size());
    if (occupited_spots >= max_pakred_vehicles_)
    {
        // a lot of them now, check very later
        Schedule(RandomInt(10000, 20000), [this] { SpawnParkedVehicles(); });
        return;
    }

    auto& spot_idx = available_parking_spots_[rand() % available_parking_spots_.size()];
    auto& spot = parking_spots_[spot_idx];

    auto& vehicle = SpawnRandomVehicle(spot.pos + glm::dvec3(0.0, 0.0, 2.0), spot.yaw, false);
    ReserveParkingSpot(vehicle, spot_idx);

    Schedule(RandomInt(50, 150), [this] { SpawnParkedVehicles(); });
}

void game::OpenWorld::ReserveParkingSpot(DrivableVehicle& vehicle, uint32_t spot_index)
{
    parking_spots_[spot_index].reserved_until = GetTime() + 60000; // reserve for 60s

    // reserve again
    vehicle.Schedule(RandomInt(40000, 50000), [this, &vehicle, spot_index] { 
        ReserveParkingSpot(vehicle, spot_index);
    });
}
