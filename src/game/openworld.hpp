#pragma once

#include "enterable_world.hpp"
#include "npc_character.hpp"

namespace game
{

class Game;

struct ParkingSpot
{
    glm::dvec3 pos;
    float yaw;
    int64_t reserved_until = 0;
};

class OpenWorld : public EnterableWorld
{
public:
    using Super = EnterableWorld;

    OpenWorld(Game& game);

    virtual void Update(int64_t delta_time) override;
    virtual void PlayerInput(Player& player, PlayerInputType type, bool enabled) override;

    virtual glm::dvec3 GetSpawnPoint() override;

private: 
    void CreateSpawnpoints();

    void SpawnNpcs();
    game::DrivableVehicle& SpawnRandomVehicle(const glm::dvec3& pos, float yaw, bool auto_despawn = false);
    game::NpcCharacter& SpawnRandomNpc();
    void SpawnNpcVehicleWithPassengers();

    void CreateTuningGarage(const glm::dvec3& position, float yaw);
    void CreatePermaItemPickups(const std::string& item_name);
    void CreatePermaItemPickup(const glm::dvec3& position, const std::string& item);

    void RecoverPlayer(Player& player);
    bool GetRecoveryPosition(const glm::dvec3& current, glm::dvec3& recovery);

    void SpawnParkedVehicles();

    void ReserveParkingSpot(DrivableVehicle& vehicle, uint32_t spot_index);

private:
    Game& game_;
    float daytime_offset_ = 0.0f;
    
    // std::vector<NpcCharacter*> npcs_;
    size_t num_npcs_ = 0;
    size_t last_spz_ = 0;

    uint32_t max_pakred_vehicles_ = 0;
    std::vector<ParkingSpot> parking_spots_;
    std::vector<uint32_t> available_parking_spots_;

    std::vector<glm::dvec3> spawnpoints_;

};

}