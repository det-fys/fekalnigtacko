#include "client_session.hpp"

#include "client/app.hpp"
#include <iostream>
// #include <glm/gtx/common.hpp>

#include "version.hpp"
#include "utils.hpp"
#include "vehicleview.hpp"
#include "assets/asset_manager.hpp"
#include "assets/item.hpp"
#include "game/player_hud_data.hpp"
#include "utils/math.hpp"

game::view::ClientSession::ClientSession(App& app) : app_(app), hud_(app.GetTime())
{
    // send login
    auto msg = BeginMsg(net::MSG_ID);
    msg.Write(net::VersionStr(std::string_view(FEKAL_VERSION)));
    msg.Write(net::PlayerName(app.GetUserName()));
}

bool game::view::ClientSession::ProcessMessage(net::InMessage& msg)
{
    while (true)
    {
        net::MessageType type = net::MSG_NONE;
        if (!msg.Read(type))
            return true;

        if (type == net::MSG_NONE || type >= net::MSG_COUNT)
            return false;

        if (!ProcessSingleMessage(type, msg))
            return false;
    }
}

bool game::view::ClientSession::ProcessSingleMessage(net::MessageType type, net::InMessage& msg)
{
    MSGDEBUG(std::cout << "[MSG] received " << (uint32_t)type << std::endl;)

    switch (type)
    {
    case net::MSG_CHWORLD:
        return ProcessWorldMsg(msg);

    case net::MSG_CAM:
        return ProcessCameraMsg(msg);

    case net::MSG_CHAT:
        return ProcessChatMsg(msg);

    case net::MSG_HUD:
        return ProcessHudMsg(msg);

    case net::MSG_HUDEVENT:
        return ProcessDamageMsg(msg);

    case net::MSG_USETARGET:
        return ProcessUseTargetMsg(msg);

    case net::MSG_REMOTEMENU:
        return ProcessMenuMsg(msg);

    default:
        // try pass the msg to world
        if (world_ && world_->ProcessMsg(type, msg))
            return true;

        return false;
    }
}

void game::view::ClientSession::Input(game::PlayerInputType in, bool pressed, bool repeated)
{
    if (pressed && ProcessMenuInput(in))
        return;

    if (repeated)
        return;

    SendInput(in, pressed);
}

void game::view::ClientSession::ProcessMouseMove(float delta_yaw, float delta_pitch)
{
    auto sens_mult = glm::mix(1.0f, 0.3f, camera_controller_.GetAimFactor());
    if (camera_controller_.ShouldDrawScope())
    {
        sens_mult = 0.1f;
    }

    float yaw = glm::mod(camera_controller_.GetYaw() + delta_yaw * sens_mult, glm::two_pi<float>());

    float pitch = camera_controller_.GetPitch() + delta_pitch * sens_mult;
    pitch = glm::clamp(pitch, glm::radians(-89.0f), glm::radians(89.0f)); // Clamp pitch to avoid gimbal lock
    
    camera_controller_.SetViewAngles(yaw, pitch);
}

void game::view::ClientSession::ChatInput(std::string_view line)
{
    auto msg = BeginMsg(net::MSG_CHAT);
    msg.Write(net::ChatMessage(line));
}

void game::view::ClientSession::Update(const UpdateInfo& info)
{
    if (world_)
    {
        world_->Update(info);
        SendViewAngles(info.time);
        UpdateCamera(info);
    }

    UpdateHud(info.delta_time);
}

void game::view::ClientSession::Draw(const gfx::DrawContext& ctx, gui::Context& gui)
{
    if (world_)
    {
        DrawWorld(ctx, gui);

        if (ctx.pass == gfx::DRAW_PASS_MAIN && world_->IsLoaded())
        {
            hud_.Draw(gui);
        }
    }

    if (ctx.pass == gfx::DRAW_PASS_MAIN)
    {
        DrawMenus(gui);
    }
}

gfx::Environment game::view::ClientSession::GetEnv() const
{
    return world_ ? world_->GetEnv() : gfx::Environment{};
}

float game::view::ClientSession::GetMapChunkSize() const
{
    return world_ ? world_->GetMapChunkSize() : 1.0f;
}

gfx::CameraParams game::view::ClientSession::GetCameraParams() const
{
    gfx::CameraParams cam{};
    cam.eye = camera_controller_.GetEye();
    cam.dir = camera_controller_.GetForward();
    cam.up = camera_controller_.GetUp();
    cam.fov = camera_controller_.GetFov();
    return cam;
}

audio::Master& game::view::ClientSession::GetAudioMaster() const
{
    return app_.GetAudioMaster();
}

bool game::view::ClientSession::ProcessWorldMsg(net::InMessage& msg)
{
    try
    {
        world_ = std::make_unique<WorldView>(*this, msg);
    }
    catch (const EntityInitError&)
    {
        return false;
    }

    return true;
}

bool game::view::ClientSession::ProcessCameraMsg(net::InMessage& msg)
{
    if (!msg.Read(camera_info_.character_entnum) || !msg.Read(camera_info_.rideable_entnum) || !msg.Read(camera_info_.flags))
        return false;

    return true;
}

bool game::view::ClientSession::ProcessChatMsg(net::InMessage& msg)
{
    net::ChatMessage chatm;
    if (!msg.Read(chatm))
        return false;

    // app_.AddChatMessagePrefix("Server", chatm);
    app_.AddChatMessage(chatm);
    return true;
}

bool game::view::ClientSession::ProcessHudMsg(net::InMessage& msg)
{
    PlayerHudFields fields{};
    if (!msg.Read(fields))
        return false;

    PlayerHudData hud_data{};

    if (fields & PHUD_BALANCE)
    {
        if (!msg.Read(hud_data.balance))
            return false;

        hud_.SetBalance(hud_data.balance);
    }

    if (fields & PHUD_HEALTH)
    {
        if (!msg.Read(hud_data.character.health))
            return false;

        hud_.SetHealth(static_cast<float>(hud_data.character.health));
    }

    if (fields & PHUD_WEAPON_SLOTS)
    {
        if (!msg.Read(hud_data.character.weapon_slots))
            return false;
        
        hud_.SetWeaponSlots(hud_data.character.weapon_slots);
    }

    if (fields & PHUD_ITEM)
    {
        net::ModelName item_name;
        if (!msg.Read(item_name))
            return false;

        hud_data.character.held_item = item_name;

        // determine clip size
        std::string displayname = hud_data.character.held_item;
        size_t clip_size = 0;
        size_t item_slot = 0;
        if (!hud_data.character.held_item.empty())
        {
            auto item = assets::AssetManager::GetInstance().Get<assets::Item>(hud_data.character.held_item);
            displayname = item->displayname;
            clip_size = item->clip_size;
            item_slot = item->slot;
        }

        hud_.SetItemInfo(displayname, item_slot, clip_size);
    }

    if (fields & PHUD_AMMO_LOADED)
    {
        if (!msg.Read(hud_data.character.ammo_loaded))
            return false;

        hud_.SetLoadedAmmo(static_cast<size_t>(hud_data.character.ammo_loaded));
    }

    if (fields & PHUD_AMMO_TOTAL)
    {
        if (!msg.Read(hud_data.character.ammo_total))
            return false;

        hud_.SetTotalAmmo(static_cast<size_t>(hud_data.character.ammo_total));
    }

    if (fields & PHUD_DEATH)
    {
        if (!msg.Read(hud_data.character.dead))
            return false;

        hud_.SetDead(hud_data.character.dead > 0);
    }

    return true;
}

bool game::view::ClientSession::ProcessDamageMsg(net::InMessage& msg)
{
    DamageEventType type;
    if (!msg.Read(type))
        return false;

    if (type == DAMAGE_EVENT_RECEIVED)
    {
        hud_.ShowDamageReceived();
    }
    else
    {
        hud_.ShowDamageDealt(type == DAMAGE_EVENT_DEALT_KILL);
    }

    return true;
}

bool game::view::ClientSession::ProcessUseTargetMsg(net::InMessage& msg)
{
    net::UseTargetName text, error_text;
    float delay;

    if (!msg.Read(text) || !msg.Read(error_text) || !msg.Read<net::UseDelayQ>(delay))
        return false;

    hud_.SetUseTargetData(text, error_text, delay);
    return true;
}

bool game::view::ClientSession::ProcessMenuMsg(net::InMessage& msg)
{
    net::MenuId id;
    net::MenuMessageType type;

    if (!msg.Read(id) || !msg.Read(type))
        return false;

    switch (type)
    {
    case net::MMSG_CREATE: {
        if (FindMenu(id))
            return false;

        remote_menus_.push_back(std::make_unique<RemoteMenuView>(*this, id));
        return true;
    }

    case net::MMSG_CLOSE: {
        std::erase_if(remote_menus_, [id](auto& menu) { return menu->GetId() == id; });
        return true;
    }

    default: {
        auto menu = FindMenu(id);
        if (!menu)
            return false;

        return menu->ProcessMessage(type, msg);
    }
    }
}

void game::view::ClientSession::UpdateCamera(const UpdateInfo& info)
{
    auto character = world_->GetEntity(camera_info_.character_entnum);
    camera_controller_.SetCharacterTransform(character ? &character->GetRoot().matrix : nullptr);
    
    auto rideable = world_->GetEntity(camera_info_.rideable_entnum);
    camera_controller_.SetRideableTransform(rideable ? &rideable->GetRoot().matrix : nullptr);
    
    camera_controller_.SetAiming(camera_info_.flags & CAM_AIMING);
    camera_controller_.SetAimType(camera_info_.flags & CAM_AIM_CROSSHAIR, camera_info_.flags & CAM_AIM_SCOPE);
    camera_controller_.SetFirstPerson(camera_info_.flags & CAM_FIRST_PERSON);

    camera_controller_.Update(info.delta_time);
    camera_controller_.Recalculate(world_.get());

    hud_.SetDisplayCrosshair(camera_controller_.ShouldDrawCrosshair());
    hud_.SetDisplayScope(camera_controller_.ShouldDrawScope());

    // hide character if scope
    if (character)
    {
        character->SetVisible(!camera_controller_.ShouldDrawScope());
    }

    // update audio
    // auto basis = BasisFromDir(camera_controller_.GetForward());
    glm::mat3 basis;
    basis[1] = glm::normalize(camera_controller_.GetForward());
    basis[2] = glm::normalize(camera_controller_.GetUp());
    basis[0] = glm::normalize(glm::cross(basis[1], basis[2]));

    auto camera_world = glm::mat4(
        glm::vec4(basis[0], 0.0f),
        glm::vec4(basis[1], 0.0f),
        glm::vec4(basis[2], 0.0f),
        glm::vec4(camera_controller_.GetEye(), 1.0f)
    );

    GetAudioMaster().SetListenerOrientation(camera_world);
}

void game::view::ClientSession::DrawWorld(const gfx::DrawContext& ctx, gui::Context& gui)
{
    DrawArgs draw_args(ctx, gui);
    world_->Draw(draw_args);
}

void game::view::ClientSession::SendInput(game::PlayerInputType type, bool enable)
{
    auto msg = BeginMsg(net::MSG_IN);
    uint8_t val = type;
    if (enable)
        val |= 128;
    msg.Write(val);
}

void game::view::ClientSession::SendViewAngles(float time)
{
    if (time - last_send_time_ < 0.040f)
        return;

    net::ViewYawQ yaw_q;
    net::ViewPitchQ pitch_q;
    yaw_q.Encode(camera_controller_.GetYaw());
    pitch_q.Encode(camera_controller_.GetPitch());

    if (yaw_q.value == view_yaw_q_.value && pitch_q.value == view_pitch_q_.value)
        return;

    auto msg = BeginMsg(net::MSG_VIEWANGLES);
    msg.Write(yaw_q.value);
    msg.Write(pitch_q.value);

    view_yaw_q_.value = yaw_q.value;
    view_pitch_q_.value = pitch_q.value;
    last_send_time_ = time;
}

void game::view::ClientSession::DrawMenus(gui::Context& gui) const
{
    if (remote_menus_.empty())
        return;

    auto& top_menu = *remote_menus_.back();
    top_menu.Draw(gui, glm::vec2(20.0f, 100.0f));

}

bool game::view::ClientSession::ProcessMenuInput(game::PlayerInputType in)
{
    if (remote_menus_.empty())
        return false;

    gui::MenuInput mi;
    if (!InputToMenuInput(in, mi))
        return false;

    remote_menus_.back()->Input(mi, app_.GetTime());
    return true;
}

game::view::RemoteMenuView* game::view::ClientSession::FindMenu(net::MenuId id) const
{
    for (auto& menu : remote_menus_)
    {
        if (menu->GetId() == id)
            return menu.get();
    }

    return nullptr;
}

void game::view::ClientSession::UpdateHud(float dt)
{
    // update vehicle gauges
    auto vehicle = (world_ && camera_info_.rideable_entnum != 0)
                       ? dynamic_cast<VehicleView*>(world_->GetEntity(camera_info_.rideable_entnum))
                       : nullptr;

    hud_.SetDisplayVehicleGauges(vehicle != nullptr);
    if (vehicle)
    {
        hud_.SetVehicleRPM(vehicle->GetEngineRpm());
        hud_.SetVehicleSpeed(vehicle->GetSpeed());
        hud_.SetVehicleGear(vehicle->GetGear());
    }

    hud_.Update(dt);
}
