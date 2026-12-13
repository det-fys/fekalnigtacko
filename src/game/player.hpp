#pragma once

#include <set>
#include <unordered_set>
#include <memory>

#include <glm/glm.hpp>
#include <glm/gtx/hash.hpp>

#include "net/defs.hpp"
#include "net/inmessage.hpp"
#include "net/msg_producer.hpp"
#include "utils/defs.hpp"
#include "player_input.hpp"
#include "remote_menu.hpp"
#include "camera_info.hpp"
#include "camera_controller.hpp"
#include "player_hud_data.hpp"
#include "db/db.hpp"

namespace game
{

class Game;
class World;
class Entity;

class Player : public net::MsgProducer
{
public:
    Player(Game& game, db::PlayerId id);
    DELETE_COPY_MOVE(Player)

    bool ProcessMsg(net::MessageType type, net::InMessage& msg);
    void Update();

    void SetWorld(World* world);

    void SetCamera(const CameraInfo& camera_info);
    void SendChat(const std::string& text);
    void SetUseTarget(const std::string& text, const std::string& error_text, float delay);

    RemoteMenu& DisplayMenu(std::string title);
    void CloseMenu(const RemoteMenu& menu);
    bool HasOpenMenu() const { return (bool)remote_menu_; }

    PlayerCharacterHudData& GetCharacterHudData();
    void ResetCharacterHudData();

    void DisplayDamageEvent(DamageEventType type);

    const std::string& GetName() const { return name_; }

    PlayerInputFlags GetInput() const { return in_; }
    PlayerInputFlags GetNewInput() const { return in_new_; }
    float GetViewYaw() const { return camera_controller_.GetYaw(); }
    float GetViewPitch() const { return camera_controller_.GetPitch(); }
    bool GetView(glm::dvec3& eye, glm::vec3& forward);

    const glm::dvec3 GetCullPos() const { return cull_pos_; }

    void SetAdmin(bool admin) { is_admin_ = admin; }
    bool IsAdmin() const { return is_admin_; }

    bool ChangeBalance(int64_t delta, const std::string& desc);

    ~Player();

private:
    // world sync
    void SyncWorld();
    void UpdateCullPos();
    void SendWorldMsg();
    void SendWorldUpdateMsg();
    void SendHudUpdate();
    void SendDamageEvents();
    void SendDamageEvent(DamageEventType type);
    void SendEnv();

    // chunk sync
    void SyncChunks();
    void UpdateChunkArea();
    void SendChunkLayout(const glm::ivec2& coord);
    void SendChunkForget(const glm::ivec2& coord);

    // entities sync
    void SyncEntities();
    bool ShouldSeeEntity(const Entity& entity) const;
    void SendInitEntity(const Entity& entity);
    void SendDestroyEntity(net::EntNum entnum);

    // msg handlers
    bool ProcessInputMsg(net::InMessage& msg);
    bool ProcessViewAnglesMsg(net::InMessage& msg);
    bool ProcessMenuActionMsg(net::InMessage& msg);
    bool ProcessChatMsg(net::InMessage& msg);

    // events
    void Input(PlayerInputType type, bool enabled);

    // menu sync
    void SendMenuMsgs();

    void UpdateCamera();

    // db
    void LoadName();
    void LoadBalance();

private:
    Game& game_;

    db::PlayerId id_ = 0;
    std::string name_;

    // world
    World* world_ = nullptr;
    World* known_world_ = nullptr;
    std::set<net::EntNum> known_ents_;
    int64_t last_env_time_ = -10000;

    // procedural world
    std::optional<glm::ivec2> current_chunk_;
    std::unordered_set<glm::ivec2> known_chunks_;
    std::vector<glm::ivec2> chunk_queue_;

    PlayerInputFlags in_ = 0;
    PlayerInputFlags in_new_ = 0;

    CameraInfo camera_info_;
    CameraController camera_controller_;
    glm::dvec3 cull_pos_{0.0};
    bool first_person_desired_ = false;

    // menus
    // TODO: allow more menus
    net::MenuId menu_id_ = 0;
    std::unique_ptr<RemoteMenu> remote_menu_;

    // hud
    PlayerHudData hud_data_[2];
    uint8_t dmg_event_flags_ = 0;

    bool is_admin_ = false;
};

}