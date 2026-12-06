#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "assets/vehiclemdl.hpp"
#include "deform_grid.hpp"
#include "entity.hpp"
#include "vehicle_sync.hpp"
#include "vehicle_tuning.hpp"
#include "vehicle_sim.hpp"
#include "world.hpp"

namespace game
{

using VehicleInputFlags = uint8_t;

enum VehicleInputType
{
    VIN_FORWARD,
    VIN_BACKWARD,
    VIN_LEFT,
    VIN_RIGHT,
    VIN_HANDBRAKE,
    VIN_SHIFT_UP,
    VIN_SHIFT_DOWN,
};

struct VehicleSpawnInfo
{
    glm::dvec3 position;
    float yaw;
    VehicleTuning tuning;
};

class Vehicle : public Entity
{
public:
    using Super = Entity;

    Vehicle(World& world, const VehicleSpawnInfo& info);

    virtual void Update() override;
    virtual void SendInitData(Player& player, net::OutMessage& msg) const override;

    virtual void OnContact(const collision::ContactInfo& info) override;
    virtual void ReceiveDamage(const DamageInfo& damage) override;

    void SetInput(VehicleInputType type, bool enable);
    void SetInputs(VehicleInputFlags inputs) { in_ = inputs; }

    void SetPosition(const glm::dvec3& pos);

    float GetSpeed() const;

    void SetSteering(bool analog, float value = 0.0f);
    float GetSteering() const { return physics_->GetSteering(); }
    const std::vector<VehicleWheelState>& GetWheelStates() const { return physics_->GetWheelStates(); }

    void SetEngineOn(bool engine_on) { engine_on_ = engine_on; }
    bool GetEngineOn() const { return engine_on_; }

    void SetLightsOn(bool lights_on) { lights_on_ = lights_on; }
    bool GetLightsOn() const { return lights_on_; }

    virtual void SetTuning(const VehicleTuning& tuning);

    const std::string& GetModelName() const { return tuning_.model; }
    const std::shared_ptr<const assets::VehicleModel>& GetModel() const { return model_; }
    
    const VehicleTuning& GetTuning() const { return tuning_; }
    const std::shared_ptr<const VehicleTuningList>& GetTuningList() const { return tuninglist_; }
    const VehicleTuningContext& GetTuningResult() const { return tuning_ctx_; }

    void SetInvulnerable(bool invulnerable) { invulnerable_ = invulnerable; }
    void SetDestroyedRemoveTime(int64_t time) { destroyed_remove_time_ = time; }

    float GetHealth() const { return health_; }
    float GetWindowHealth() const { return window_health_; }

protected:
    VehiclePhysics* GetPhysics() { return physics_.get(); }
    virtual void OnPhysicsChanged() {}

private:
    void UpdateDestruction();
    void ProcessInput();
    void UpdateCrash();
    void UpdateLights();
    void UpdateSyncState();

    VehicleSyncFieldFlags WriteState(net::OutMessage& msg, const VehicleSyncState& base) const;
    void SendUpdateMsg();

    void ApplyDamage(HumanCharacter* inflictor, float damage, float window_damage, bool fast_explo);

    void WriteDeformSync(net::OutMessage& msg) const;
    void Deform(const glm::vec3& pos, const glm::vec3& deform, float radius);
    void SendDeformMsg(const net::PositionQ& pos, const net::PositionQ& deform);
    void SendDeformSyncMsg();

    void ApplyTuning(const VehicleTuning& tuning);

    void WriteTuning(net::OutMessage& msg) const;

    void Explode();
    void RandomizeDeform();

    void CheckUnderGround();

private:
    VehicleTuning tuning_;
    std::shared_ptr<const assets::VehicleModel> model_;
    std::shared_ptr<const VehicleTuningList> tuninglist_;

    VehicleTuningContext tuning_ctx_{};
    std::unique_ptr<VehiclePhysics> physics_;

    bool steering_analog_ = false;
    float target_steering_ = 0.0f;

    VehicleFlags flags_ = VF_NONE;
    VehicleSyncState sync_[2];
    size_t sync_current_ = 0;

    VehicleInputFlags in_ = 0;
    VehicleInputFlags prev_in_ = 0;

    float health_ = 100.0f;
    bool exploded_ = false;
    float window_health_ = 100.0f;
    bool invulnerable_ = false;
    int64_t destroyed_remove_time_ = 50000;
    size_t explosion_timer_ = 0;
    net::EntNum destroyer_num_ = 0;

    float crash_intensity_ = 0.0f;
    size_t no_crash_frames_ = 0;
    glm::vec3 prev_velocity_ = glm::vec3(0.0f);

    std::unique_ptr<DeformGrid> deformgrid_;

    bool engine_on_ = false;
    bool lights_on_ = false;

};

} // namespace game
