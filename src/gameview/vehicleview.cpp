#include "vehicleview.hpp"

#include "assets/asset_manager.hpp"
#include "net/utils.hpp"
#include "worldview.hpp"
#include "utils/random.hpp"
#include "utils/math.hpp"

#include <iostream>
#include <ranges>

game::view::VehicleView::VehicleView(WorldView& world, net::InMessage& msg)
    : EntityView(world, msg)
{
    net::ModelName modelname;
    if (!msg.Read(modelname))
        throw EntityInitError();

    model_ = assets::AssetManager::GetInstance().Get<assets::VehicleModel>(std::string(modelname));
    model_view_ = assets::AssetManager::GetInstance().Get<ModelView>(model_->GetModel()->GetAssetName());
    InitMesh();
    InitLights();
    InitSteeringWheel();
    
    auto& modelwheels = model_->GetWheels();
    wheels_.resize(modelwheels.size());
    
    for (size_t i = 0; i < wheels_.size(); ++i)
    {
        wheels_[i].node.parent = &root_;
    }
    
    if (!ReadTuning(msg) || !ReadState(&msg) || !ReadDeformSync(msg))
        throw EntityInitError();
    
    // init the other transform to identical
    state_[0] = state_[1];
    root_.local = state_[0].trans;

    snd_engine_ = assets::AssetManager::GetInstance().Get<audio::Sound>("engine_rpm2000");

    radius_ = 20.0f;
    
    colors_[VCS_OTHER] = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
}

bool game::view::VehicleView::ProcessMsg(net::EntMsgType type, net::InMessage& msg)
{
    switch (type)
    {
    case net::EMSG_DEFORM:
        return ProcessDeformMsg(msg);
    case net::EMSG_DEFORM_SYNC:
        return ProcessDeformSyncMsg(msg);
    case net::EMSG_TUNING:
        return ReadTuning(msg);
    default:
        return Super::ProcessMsg(type, msg);
    }
}

bool game::view::VehicleView::ProcessUpdateMsg(net::InMessage* msg)
{
    return ReadState(msg);
}

void game::view::VehicleView::Update(const UpdateInfo& info)
{
    Super::Update(info);

    float tps = 25.0f;
    float t = (info.time - update_time_) * tps * 0.8f; // assume some jitter, interpolate for longer
    t = glm::clamp(t, 0.0f, 2.0f);
    auto t_clamped = glm::clamp(t, 0.0f, 1.0f);
    root_.local = FarTransform::Lerp(state_[0].trans, state_[1].trans, t);
    root_.UpdateMatrix();

    // update steering/speed/rpm
    steering_ = glm::mix(state_[0].steering, state_[1].steering, t_clamped);
    speed_ = glm::mix(state_[0].speed, state_[1].speed, t_clamped);
    engine_rpm_ = glm::mix(state_[0].engine_rpm, state_[1].engine_rpm, t_clamped);


    const auto& wheels = model_->GetWheels();
    for (size_t i = 0; i < wheels.size(); ++i)
    {
        // update wheel transform
        auto& wheelstate = wheels_[i];
        auto& wheeltrans = wheelstate.node.local;
        wheeltrans.position = wheels[i].position;
        wheeltrans.position.z += wheelstate.z_offset;
        
        // rotate
        wheelstate.rotation += info.delta_time * wheelstate.speed;

        wheeltrans.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);        
        wheeltrans.rotation = glm::rotate(wheeltrans.rotation, wheelstate.steering, glm::vec3(0, 0, 1));
        wheeltrans.rotation = glm::rotate(wheeltrans.rotation, wheelstate.rotation, glm::vec3(1, 0, 0));
        
        const auto& type = wheels[i].type;
        if (type == assets::WHEEL_FL || type == assets::WHEEL_RL)
            wheeltrans.rotation = glm::rotate(wheeltrans.rotation, glm::radians(180.0f), glm::vec3(0, 1, 0));
        
        wheels_[i].node.UpdateMatrix();
    }

    UpdateSounds(info.delta_time);
    UpdateLights(info.delta_time);
    UpdateSteeringWheel();
}

void game::view::VehicleView::Draw(const DrawArgs& args)
{
    if (args.ctx.frustum.IsSphereVisible(Sphere{ root_.GetGlobalPosition(), 5.0f }))
    {
        Super::Draw(args);
        DrawBaseModel(args);
        DrawWheels(args);
        DrawSteeringWheel(args);

        //// temp deforms
        // for (const auto& [pos, deform] : debug_deforms_)
        //{
        //     glm::vec3 start = root_.matrix * glm::vec4(pos, 1.0f);
        //     glm::vec3 end = root_.matrix * glm::vec4(pos + deform, 1.0f);
        //     glm::vec3 end2 = end + glm::vec3(0.0f, 0.0f, 0.1f);

        //    args.dlist.AddBeam(start, end, 0xFFFFFF00, 0.01f);
        //    args.dlist.AddBeam(end, end2, 0xFFFF00FF, 0.01f);
        //}
    }

    DrawLights(args);
}

void game::view::VehicleView::InitMesh()
{
    // create broken window material
    {
        gfx::MaterialInfo info{};
        info.texture = assets::AssetManager::GetInstance().Get<gfx::Texture>("carbrokenwindows");
        info.properties.blend = gfx::MATERIAL_BLEND_TYPE_OPACITY;
        info.properties.twosided = true;
        broken_window_material_.emplace(info);
    }

    // init deform
    {
        gfx::DeformGridInfo info{};
        info.min = glm::vec3(-1.0f, -2.5f, 0.10f);
        info.max = glm::vec3(1.0f, 2.0f, 1.8f);
        info.res = glm::ivec3(8, 16, 8);
        info.max_offset = 0.1f;
        deform_.emplace(info);
    }

    deform_->UpdateTexture();

    // spz
    auto& model = *model_->GetModel();
    model.GetSurfaceIndex("carwindows", window_surface_idx_);
    model.GetSurfaceIndex("spz", spz_surface_idx_);
}

bool game::view::VehicleView::ReadTuning(net::InMessage& msg)
{
    glm::vec4 recv_colors[5];

    // read colors
    for (size_t i = 0; i < 5; ++i)
    {
        uint32_t color;

        if (!net::ReadRGB(msg, color))
            return false;

        recv_colors[i] = glm::unpackUnorm4x8(color);
    }

    // read wheel models
    for (size_t i = 0; i < wheels_.size(); ++i)
    {
        net::ModelName wheelmodel_fixed;

        if (!msg.Read(wheelmodel_fixed))
            return false;

        std::string wheel_model_name = wheelmodel_fixed;

        wheels_[i].model =
            !wheel_model_name.empty()
                ? assets::AssetManager::GetInstance().Get<ModelView>(wheel_model_name)
                : assets::AssetManager::GetInstance().Get<ModelView>(model_->GetWheels()[i].model->GetAssetName());
        wheels_[i].color = recv_colors[1]; // TODO: dynamic?;
        wheels_[i].color.a = 0.0f;
    }

    colors_[VCS_PRIMARY] = recv_colors[0]; // primary
    colors_[VCS_SECONDARY] =  recv_colors[2]; // secondary
    headlight_color_ = recv_colors[3];

    UpdateDestroyedColors();

    // read SPZ info
    net::SpzText spz_text;
    if (!msg.Read(spz_text))
        return false;

    //std::string_view spz_text = "1F00001";
    uint32_t spz_mount_color = 0xFF000000 | glm::packUnorm4x8(recv_colors[4]);
    uint32_t spz_bg = 0xFFFFFFFF;
    uint32_t spz_fg = 0xFF000000;

    if (spz_text.len == 0)
    {
        spz_bg = 0x33000000;
        spz_fg = 0;
    }

    spz_.Render(spz_text, spz_mount_color, spz_bg, spz_fg);

    return true;
}

bool game::view::VehicleView::ReadState(net::InMessage* msg)
{
    auto& old_state = state_[0];
    auto& new_state = state_[1];

    old_state.trans = root_.local;
    old_state.steering = steering_;
    old_state.speed = speed_;
    old_state.engine_rpm = engine_rpm_;

    auto& root_trans = state_[1].trans;
    update_time_ = world_.GetTime();

    if (!msg)
        return true;

    // parse state delta
    VehicleSyncFieldFlags fields;
    if (!msg->Read(fields))
        return false;

    // flags
    if (fields & VSF_FLAGS)
    {
        if (!msg->Read(flags_))
            return false;
    }

    // pos
    if (fields & VSF_POSITION)
    {
        if (!net::ReadDelta(*msg, sync_.pos.x) ||
            !net::ReadDelta(*msg, sync_.pos.y) ||
            !net::ReadDelta(*msg, sync_.pos.z))
            return false;

        net::DecodeFarPosition(sync_.pos, root_trans.position);
    }

    // rot
    if (fields & VSF_ROTATION)
    {
        if (!net::ReadDelta(*msg, sync_.rot.i) ||
            !net::ReadDelta(*msg, sync_.rot.x) ||
            !net::ReadDelta(*msg, sync_.rot.y) ||
            !net::ReadDelta(*msg, sync_.rot.z))
            return false;

        net::DecodeRotation(sync_.rot, root_trans.rotation);
    }

    // steering
    if (fields & VSF_STEERING)
    {
        if (!net::ReadDelta(*msg, sync_.steering))
            return false;

        new_state.steering = sync_.steering.Decode();
    }

    // speed and rpm
    if (fields & VSF_SPEED_RPM)
    {
        if (!net::ReadDelta(*msg, sync_.speed) || !net::ReadDelta(*msg, sync_.engine_rpm))
            return false;

        new_state.speed = sync_.speed.Decode();
        new_state.engine_rpm = sync_.engine_rpm.Decode();
    }

    // gear
    if (fields & VSF_GEAR)
    {
        if (!msg->Read(sync_.gear))
            return false;
    }

    // wheels
    if (fields & VSF_WHEELS)
    {
        for (size_t i = 0; i < wheels_.size(); ++i)
        {
            if (!net::ReadDelta(*msg, sync_.wheels[i].z_offset) || !net::ReadDelta(*msg, sync_.wheels[i].speed))
                return false;
        }
    }

    const auto& wheels = model_->GetWheels();
    for (size_t i = 0; i < wheels_.size(); ++i)
    {
        auto& wheel = wheels_[i];
        wheel.z_offset = sync_.wheels[i].z_offset.Decode();
        wheel.speed = sync_.wheels[i].speed.Decode();

        wheel.steering = i < 2 ? new_state.steering : 0.0f;
    }

    return true;
}

bool game::view::VehicleView::ReadDeformSync(net::InMessage& msg)
{
    net::NumTexels numtexels;
    if (!msg.Read(numtexels))
        return false;

    auto texels = deform_->grid.GetData();
    std::ranges::fill(texels, glm::i8vec3(0));

    size_t current = 0;
    for (size_t i = 0; i < numtexels; ++i)
    {
        int64_t diff;
        if (!msg.ReadVarInt(diff))
            return false;

        current += static_cast<size_t>(diff);

        if (current >= texels.size())
            return false;

        auto& texel = texels[current];
        for (size_t j = 0; j < 3; ++j)
        {
            if (!msg.Read(texel[j]))
                return false;
        }
    }

    deform_->UpdateTexture();

    return true;
}

bool game::view::VehicleView::ProcessDeformMsg(net::InMessage& msg)
{
    net::PositionQ pos_q, deform_q;
    if (!net::ReadPositionQ(msg, pos_q) || !net::ReadPositionQ(msg, deform_q))
        return false;

    glm::vec3 pos, deform;
    net::DecodePosition(pos_q, pos);
    net::DecodePosition(deform_q, deform);

    deform_->grid.ApplyImpulse(pos, deform, 0.3f);
    deform_->UpdateTexture();

    //debug_deforms_.emplace_back(std::make_tuple(pos, deform));

    return true;


}

bool game::view::VehicleView::ProcessDeformSyncMsg(net::InMessage& msg)
{
    return ReadDeformSync(msg);
}

void game::view::VehicleView::InitLights()
{
    // headlights
    for (size_t i = 0; i < 2; ++i)
    {
        std::string loc_name = std::string("headlight") + static_cast<char>('0' + i);
        auto loc = model_->GetLocation(loc_name);

        if (!loc)
            break;

        if (!light_cone_mdl_)
        {
            light_cone_mdl_ = assets::AssetManager::GetInstance().Get<ModelView>("headlightcone");
        }

        light_cone_node_[i].parent = &root_;
        light_cone_node_[i].local.position = loc->position + glm::vec3(0.0f, -0.2f, 0.03f); // offset of cone

        headlight_pos_[i] = loc->position;

        ++num_headlights_;
    }

    // rearlights
    for (size_t i = 0; i < 2; ++i)
    {
        std::string loc_name = std::string("rearlight") + static_cast<char>('0' + i);
        auto loc = model_->GetLocation(loc_name);

        if (!loc)
            break;

        rearlight_pos_[i] = loc->position;
        ++num_rearlights_;
    }

    // brakinglights
    for (size_t i = 0; i < 2; ++i)
    {
        std::string loc_name = std::string("brakinglight") + static_cast<char>('0' + i);
        auto loc = model_->GetLocation(loc_name);

        if (!loc)
            break;

        brakinglights_pos_[i] = loc->position;
        ++num_brakinglights_;
    }

    // reverselights
    for (size_t i = 0; i < 2; ++i)
    {
        std::string loc_name = std::string("reverselight") + static_cast<char>('0' + i);
        auto loc = model_->GetLocation(loc_name);

        if (!loc)
            break;

        reverselights_pos_[i] = loc->position;
        ++num_reverselights_;
    }
}

void game::view::VehicleView::InitSteeringWheel()
{
    auto loc = model_->GetLocation("steerw");
    if (!loc)
        return;

    steerw_transform_ = FarTransform::FromNearTransform(*loc);
    steerw_model_ = assets::AssetManager::GetInstance().Get<ModelView>("steerw");
    steerw_node_.parent = &GetRoot();
    has_steerw_ = true;
}

void game::view::VehicleView::UpdateSounds(float dt)
{
    if (!world_.IsLoaded())
        return;

    bool engine_on = (flags_ & VF_ENGINE_ON) > 0;

    if (engine_on && !snd_engine_src_)
    {
        snd_engine_src_ = audioplayer_.PlaySound(snd_engine_, &root_);
        snd_engine_src_->SetLooping(true);
    }
    else if (!engine_on && snd_engine_src_)
    {
        snd_engine_src_->Delete();
        snd_engine_src_ = nullptr;
    }

    MoveToward(throttle_, (flags_ & VF_ACCELERATING) ? 1.0f : 0.0f, dt / 0.1f);

    if (snd_engine_src_)
    {
        //float pitch = glm::mix(1.0f, 7.0f, UnMix(1000.0f, 7000.0f, glm::round(engine_rpm_)));
        float pitch = engine_rpm_ / 2000.0f;
        //std::cout << "engine rpm: " << engine_rpm_ << ", pitch: " << pitch << std::endl;

        float volume = glm::mix(0.7f, 1.0f, throttle_);

        snd_engine_src_->SetPitch(pitch);
        snd_engine_src_->SetVolume(volume);
    }
}

void game::view::VehicleView::UpdateLights(float dt)
{
    float max_delta = dt * 10.0f;

    MoveToward(headlights_factor_, (flags_ & VF_LIGHTS_ON) ? 1.0f : 0.0f, max_delta);
    MoveToward(braking_lights_factor_, (flags_ & VF_BRAKING) ? 1.0f : 0.0f, max_delta);
    MoveToward(orange_lights_factor_, (flags_ & VF_ORANGE_LIGHTS_ON) ? 1.0f : 0.0f, max_delta);
    MoveToward(reverse_light_factor_, (flags_ & VF_REVERSING) ? 1.0f : 0.0f, max_delta);

    colors_[VCS_HEADLIGHTS] = glm::vec4(headlight_color_, headlights_factor_);
    colors_[VCS_REAR_LIGHTS] = glm::vec4(1.0f, 1.0f, 1.0f, headlights_factor_ * 0.5f + braking_lights_factor_ * 1.0f);
    colors_[VCS_BRAKING_LIGHTS] = glm::vec4(1.0f, 1.0f, 1.0f, braking_lights_factor_);
    colors_[VCS_ORANGE_LIGHTS] = glm::vec4(1.0f, 1.0f, 1.0f, orange_lights_factor_);
    colors_[VCS_REVERSE_LIGHT] = glm::vec4(1.0f, 1.0f, 1.0f, reverse_light_factor_);

    if (headlights_factor_ < 0.01f)
        return;

    float intensity = headlights_factor_ * 0.03f;
    headlight_cone_color_ = glm::vec4(headlight_color_ * intensity, 1.0f);

    for (size_t i = 0; i < num_headlights_; ++i)
    {
        light_cone_node_[i].UpdateMatrix();
    }
}

void game::view::VehicleView::UpdateSteeringWheel()
{
    if (!has_steerw_)
        return;

    float angle = steering_ * 2.0f * glm::two_pi<float>();

    steerw_node_.local.position = steerw_transform_.position;
    steerw_node_.local.rotation = glm::rotate(steerw_transform_.rotation, angle, glm::vec3(0, 0, 1));
    steerw_node_.UpdateMatrix();
}

void game::view::VehicleView::UpdateDestroyedColors()
{
    destroyed_colors_[VCS_PRIMARY] = glm::mix(colors_[VCS_PRIMARY], glm::vec4(0.1f, 0.1f, 0.1f, 0.0f), 0.8f);
    destroyed_colors_[VCS_SECONDARY] = glm::mix(colors_[VCS_SECONDARY], glm::vec4(0.1f, 0.1f, 0.1f, 0.0f), 0.8f);

    destroyed_colors_[VCS_HEADLIGHTS] = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
    destroyed_colors_[VCS_REAR_LIGHTS] = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
    destroyed_colors_[VCS_BRAKING_LIGHTS] = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
    destroyed_colors_[VCS_ORANGE_LIGHTS] = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
    destroyed_colors_[VCS_REVERSE_LIGHT] = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);

    destroyed_colors_[VCS_OTHER] = glm::vec4(0.2f, 0.2f, 0.2f, 0.0f);

}

void game::view::VehicleView::DrawBaseModel(const DrawArgs& args) const
{
    bool exploded = (flags_ & VF_EXPLODED) > 0;
    bool windows_broken = (flags_ & VF_BROKENWINDOWS) > 0;

    // base model
    const glm::vec4* colors = exploded ? &destroyed_colors_[0] : &colors_[0];

    gfx::DrawSurfaceCmd cmd{};
    cmd.mesh = model_view_->GetMesh().GetID();
    cmd.transform = &root_.matrix;
    cmd.colors = {colors, VCS__COUNT};

    auto d = root_.matrix.position - args.ctx.eye;
    cmd.dist = glm::dot(d, d);

    if (windows_broken)
    {
        // optimalization
        // no need for deform if windows not broken
        cmd.deform_tex = deform_->tex.GetID();
    }

    auto& dlist = args.ctx.dlist;
    auto surfaces = model_view_->GetSurfaces();

    for (size_t i = 0; i < surfaces.size(); ++i)
    {
        auto& surface = surfaces[i];

        cmd.tri_offset = surface.tri_offset;
        cmd.tri_count = surface.tri_count;
        cmd.material = surface.material->GetID();

        if (i == window_surface_idx_)
        {
            if (windows_broken)
                cmd.material = broken_window_material_->GetID();
        }
        else if (i == spz_surface_idx_)
        {
            cmd.material = spz_.GetMaterialID();
        }

        dlist.AddSurface(cmd);
    }
}

void game::view::VehicleView::DrawWheels(const DrawArgs& args) const
{
    if (flags_ & VF_NO_WHEELS)
        return;

    const auto& wheels = model_->GetWheels();
    for (size_t i = 0; i < wheels.size(); ++i)
    {
        wheels_[i].model->Draw(args.ctx, wheels_[i].node.matrix, {&wheels_[i].color, 1});
    }
}

void game::view::VehicleView::DrawLights(const DrawArgs& args) const
{
    auto& dlist = args.ctx.dlist;

    if ((flags_ & VF_EXPLODED) > 0)
        return;
    
    auto forward = glm::normalize(root_.matrix.basis[1]);
    
    if (headlights_factor_ > 0.01f)
    {
        auto spotlight_color = headlight_color_ * headlights_factor_ * 2.0f;
        glm::vec3 spotlight_pos(0.0f);

        // HEADLIGHTS
        // cones & coronas
        for (size_t i = 0; i < num_headlights_; ++i)
        {
            light_cone_mdl_->Draw(args.ctx, light_cone_node_[i].matrix, {&headlight_cone_color_, 1});

            spotlight_pos += light_cone_node_[i].GetGlobalPosition();
            dlist.AddCorona(root_.matrix.TransformPoint(headlight_pos_[i]), forward, spotlight_color, 1.0f);
        }

        // spotlight
        if (num_headlights_ > 0)
        {
            spotlight_pos /= static_cast<float>(num_headlights_);

            // spotlight
            dlist.AddSpotLight(spotlight_pos + forward * 0.1f, spotlight_color, 30.0f, forward, glm::radians(12.0f),
                               glm::radians(30.0f), gfx::LF_SHADOWS);
        }
    }

    if (headlights_factor_ + braking_lights_factor_ > 0.01f)
    {
        // REAR LIGHTS
        for (size_t i = 0; i < num_rearlights_; ++i)
        {
            auto pos = root_.matrix.TransformPoint(rearlight_pos_[i]);
            glm::vec3 color = glm::vec3(1.0f, 0.1f, 0.1f) * (headlights_factor_ * 0.5f + braking_lights_factor_ * 0.7f);

            dlist.AddCorona(pos, -forward, color, 0.3f + braking_lights_factor_ * 0.7f);
            dlist.AddSpotLight(pos, color * 0.4f, 3.0f, -forward, glm::radians(20.0f), glm::radians(80.0f), gfx::LF_DETAIL);
        }
    }

    if (braking_lights_factor_ > 0.01f)
    {
        // BRAKING LIGHT
        for (size_t i = 0; i < num_brakinglights_; ++i)
        {
            dlist.AddCorona(root_.matrix.TransformPoint(brakinglights_pos_[i]), -forward,
                            glm::vec3(1.0f, 0.1f, 0.1f) * braking_lights_factor_, 1.0f);
        }
    }

    if (reverse_light_factor_ > 0.01f)
    {
        // REVERSE LIGHT
        for (size_t i = 0; i < num_reverselights_; ++i)
        {
            auto pos = root_.matrix.TransformPoint(reverselights_pos_[i]);
            glm::vec3 color(reverse_light_factor_);

            dlist.AddCorona(pos, -forward, color, 1.0f);
            dlist.AddSpotLight(pos, color * 0.4f, 5.0f, -forward, glm::radians(12.0f), glm::radians(40.0f), gfx::LF_DETAIL);

        }
    }
}

void game::view::VehicleView::DrawSteeringWheel(const DrawArgs& args) const
{
    if (!has_steerw_)
        return;

    steerw_model_->Draw(args.ctx, steerw_node_.matrix, {});
}
