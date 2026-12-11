#include "worldenv.hpp"

#include "assets/asset_manager.hpp"

game::view::WorldEnv::WorldEnv()
{
    sunmodel_ = assets::AssetManager::GetInstance().Get<ModelView>("env_sun");
    moonmodel_ = assets::AssetManager::GetInstance().Get<ModelView>("env_moon");
    halfspheremodel_ = assets::AssetManager::GetInstance().Get<ModelView>("env_halfsphere");
    skygradientmodel_ = assets::AssetManager::GetInstance().Get<ModelView>("env_skygradient");
}

static const glm::vec4 color1(1.0f);

static const game::view::WorldEnvKeyframe env_kfs[] = {
    game::view::WorldEnvKeyframe{
        0.0f, // time
        glm::vec3(0.1f, 0.15f, 0.2f) * 0.4f, // clear color
        glm::vec3(0.4f, 0.4f, 0.4f) * 0.4f, // ambient color
        glm::vec3(0.5f, 0.8f, 1.0f) * 0.25f, // sun color
        -1.0f, // sun light source
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // sun disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.03f), // moon halfsphere color
        glm::vec4(0.7f, 0.7f, 0.7f, 0.000005f), // fog
        glm::vec4(0.04f, 0.06f, 0.08f, 0.0f),     // gradient color
    },

    game::view::WorldEnvKeyframe{
        5.0f, // time
        glm::vec3(0.15f, 0.2, 0.3f) * 0.55f, // clear color
        glm::vec3(0.5f, 0.5f, 0.5f) * 0.4f,  // ambient color
        glm::vec3(0.5f, 0.8f, 1.0f) * 0.2f, // sun color
        -1.0f, // sun light source
        glm::vec4(1.0f, 0.9f, 0.8f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.8f, 0.6f, 0.2f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon halfsphere color
        glm::vec4(1.2f, 1.1f, 1.1f, 0.000005f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 0.0f),      // gradient color
    },

    game::view::WorldEnvKeyframe{
        6.0f, // time
        //glm::vec3(0.65f, 0.8f, 1.0f) * 0.9f, // clear color
        glm::vec3(0.6f, 0.73f, 1.0f) * 1.2f,        // clear color
        glm::vec3(0.5f, 0.5f, 0.5f) * 1.1f, // ambient color
        glm::vec3(1.0f, 0.95f, 0.7f) * 0.9f, // sun color
        1.0f, // sun light source
        glm::vec4(1.0f, 0.9f, 0.8f, 1.0f), // sun disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.4f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon halfsphere color
        glm::vec4(1.2f, 1.1f, 1.1f, 0.0000007f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 0.7f),       // gradient color
    },

    game::view::WorldEnvKeyframe{
        12.0f, // time
        glm::vec3(0.6f, 0.73f, 1.0f) * 1.2f,       // clear color
        glm::vec3(0.5f, 0.5f, 0.45f) * 1.1f, // ambient color
        glm::vec3(1.0f, 0.95f, 0.7f) * 1.0f, // sun color
        1.0f, // sun light source
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.9f, 0.9f, 0.5f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon halfsphere color
        glm::vec4(1.05f, 1.05f, 1.03f, 0.00000005f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 1.0f),           // gradient color
    },

    game::view::WorldEnvKeyframe{
        17.0f, // time
        glm::vec3(0.6f, 0.73f, 1.0f) * 1.2f,         // clear color
        glm::vec3(0.5f, 0.5f, 0.4f) * 1.4f, // ambient color
        glm::vec3(1.0f, 0.95f, 0.7f) * 1.05f, // sun color
        1.0f, // sun light source
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.85f, 0.6f, 0.7f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // moon halfsphere color
        glm::vec4(1.05f, 1.05f, 1.03f, 0.00000013f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 1.0f),           // gradient color
    },

    game::view::WorldEnvKeyframe{
        17.5f, // time
        glm::vec3(0.6f, 0.73f, 1.0f) * 1.1f,        // clear color
        glm::vec3(0.8f, 0.6f, 0.4f) * 1.1f, // ambient color
        glm::vec3(1.0f, 0.8f, 0.6f) * 1.1f, // sun color
        1.0f, // sun light source
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.7f, 0.5f, 1.0f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.2f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.03f), // moon halfsphere color
        glm::vec4(1.05f, 1.05f, 1.03f, 0.0000008f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 1.0f),          // gradient color
    },

    game::view::WorldEnvKeyframe{
        18.0f, // time
        glm::vec3(0.6f, 0.8f, 1.0f) * 0.7f, // clear color
        glm::vec3(0.8f, 0.6f, 0.4f) * 0.8f, // ambient color
        glm::vec3(1.0f, 0.7f, 0.6f) * 0.2f, // sun color
        1.0f, // sun light source
        glm::vec4(1.0f, 0.8f, 0.7f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.7f, 0.5f, 1.0f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.2f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.03f), // moon halfsphere color
        glm::vec4(1.05f, 1.05f, 1.03f, 0.000001f), // fog
        glm::vec4(0.3f, 0.6f, 1.0f, 0.5f),         // gradient color
    },

    game::view::WorldEnvKeyframe{
        19.0f, // time
        glm::vec3(0.1f, 0.15f, 0.2f) * 0.7f, // clear color
        glm::vec3(0.4f, 0.4f, 0.4f) * 0.5f,   // ambient color
        glm::vec3(1.0f, 0.7f, 0.6f) * 0.3f, // sun color
        0.0f, // sun light source
        glm::vec4(1.0f, 0.5f, 0.3f, 1.0f), // sun disc color
        glm::vec4(1.0f, 0.5f, 0.2f, 0.8f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.03f), // moon halfsphere color
        glm::vec4(0.7f, 0.7f, 0.7f, 0.000003f), // fog
        glm::vec4(0.04f, 0.06f, 0.08f, 0.0f),   // gradient color
    },

    game::view::WorldEnvKeyframe{
        20.0f, // time
        glm::vec3(0.1f, 0.15f, 0.2f) * 0.5f, // clear color
        glm::vec3(0.4f, 0.4f, 0.4f) * 0.5f,   // ambient color
        glm::vec3(0.5f, 0.8f, 1.0f) * 0.25f, // sun color
        -1.0f, // sun light source
        glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), // sun disc color
        glm::vec4(1.0f, 0.5f, 0.2f, 0.0f), // sun halfsphere color
        glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), // moon disc color
        glm::vec4(1.0f, 1.0f, 1.0f, 0.03f), // moon halfsphere color
        glm::vec4(0.7f, 0.7f, 0.7f, 0.000007f), // fog
        glm::vec4(0.04f, 0.06f, 0.08f, 0.0f),   // gradient color
    },


};

void game::view::WorldEnv::Draw(const gfx::DrawContext& ctx)
{
    if (ctx.pass != gfx::DRAW_PASS_MAIN)
    {
        return; // only draw this in main pass
    }

    const WorldEnvKeyframe *kf1, *kf2;

    if (daytime_ < 0.0f)
        daytime_ = 0.0f;

    const size_t num_kfs = sizeof(env_kfs) / sizeof(WorldEnvKeyframe);
    for (size_t i = 0; i < num_kfs; ++i)
    {
        if (daytime_ >= env_kfs[i].daytime)
        {
            kf1 = &env_kfs[i];
            kf2 = &env_kfs[(i + 1) % num_kfs];
        }
    }

    float t2 = kf2->daytime;
    if (t2 < daytime_)
        t2 += 24.0f;

    float t = (daytime_ - kf1->daytime) / (t2 - kf1->daytime);

    // env_.clear_color = glm::vec3(0.1f, 0.15f, 0.3f);
    // env_.ambient_light = glm::vec3(0.4f, 0.4f, 0.4f);
    // env_.sun_color = glm::vec3(0.5f, 0.8f, 1.0f) * 0.4f;
    // env_.sun_direction = glm::normalize(glm::vec3(1.0f, 1.0f, -1.0f));

    env_.clear_color = glm::mix(kf1->clear_color, kf2->clear_color, t);
    env_.ambient_light = glm::mix(kf1->ambient_color, kf2->ambient_color, t);
    env_.sun_color = glm::mix(kf1->sun_color, kf2->sun_color, t);
    // env_.fog = glm::mix(kf1->fog, kf2->fog, t);
    auto fog = glm::mix(kf1->fog, kf2->fog, t);
    env_.fog = glm::vec4(env_.clear_color * glm::vec3(fog), fog.a);

    float dist = ctx.max_distance * 1.5f + 500.0f;

    // std::cout<<daytime_<<std::endl;

    float sun_angle = (daytime_ - 12.0f) * glm::two_pi<float>() / 24.0f;

    sun_color_ = glm::mix(kf1->sun_disc_color, kf2->sun_disc_color, t);
    auto sun_matrix = glm::mat4(1.0f);
    // sun_matrix_ = glm::translate(sun_matrix_, ctx.eye);
    sun_matrix = glm::scale(sun_matrix, glm::vec3(dist));
    sun_matrix = glm::rotate(sun_matrix, 0.3f, glm::vec3(1.0f, 0.0f, 0.0f));
    sun_matrix = glm::rotate(sun_matrix, sun_angle, glm::vec3(0.0f, 1.0f, 0.0f));
    sun_matrix = glm::translate(sun_matrix, glm::vec3(0.0f, 0.0f, 1.0f));
    sun_matrix = glm::scale(sun_matrix, glm::vec3(0.7f));

    sun_halfsphere_color_ = glm::mix(kf1->sun_halfsphere_color, kf2->sun_halfsphere_color, t);
    auto sun_halfsphere_matrix = glm::scale(sun_matrix, glm::vec3(1.0f, 1.0f, 1.5f));

    moon_color_ = glm::mix(kf1->moon_disc_color, kf2->moon_disc_color, t);
    auto moon_matrix = glm::mat4(1.0f);
    // moon_matrix_ = glm::translate(moon_matrix_, ctx.eye);
    moon_matrix = glm::scale(moon_matrix, glm::vec3(dist));
    moon_matrix = glm::rotate(moon_matrix, sun_angle + glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
    moon_matrix = glm::translate(moon_matrix, glm::vec3(0.0f, 0.0f, 1.0f));
    moon_matrix = glm::scale(moon_matrix, glm::vec3(0.6f));

    moon_halfsphere_color_ = glm::mix(kf1->moon_halfsphere_color, kf2->moon_halfsphere_color, t);
    auto moon_halfsphere_matrix = glm::scale(moon_matrix, glm::vec3(1.1f, 1.1f, 1.5f));

    float sun_dir = glm::mix(kf1->sun_dir, kf2->sun_dir, t);

    if (sun_dir >= 0.0f)
    {
        env_.sun_direction = -glm::normalize(glm::vec3(sun_matrix[2]));
        env_.sun_color *= sun_dir;
    }
    else
    {
        env_.sun_direction = -glm::normalize(glm::vec3(moon_matrix[2]));
        env_.sun_color *= -sun_dir;
    }

    // gradient
    gradient_color_ = glm::mix(kf1->gradient_color, kf2->gradient_color, t);

    auto gradient_matrix = glm::mat4(1.0f);
    gradient_matrix = glm::scale(gradient_matrix, glm::vec3(dist));
    gradient_matrix = glm::translate(gradient_matrix, glm::vec3(0.0f, 0.0f, 0.6f));
    gradient_matrix = glm::scale(gradient_matrix, glm::vec3(1.0f, 1.0f, 0.5f));

    // matrices
    sun_far_matrix_ = FarMatrix::FromNearMatrix(sun_matrix, ctx.eye);
    moon_far_matrix_ = FarMatrix::FromNearMatrix(moon_matrix, ctx.eye);
    sun_halfsphere_far_matrix_ = FarMatrix::FromNearMatrix(sun_halfsphere_matrix, ctx.eye);
    moon_halfsphere_far_matrix_ = FarMatrix::FromNearMatrix(moon_halfsphere_matrix, ctx.eye);
    gradient_far_matrix_ = FarMatrix::FromNearMatrix(gradient_matrix, ctx.eye);

    const float order_dist = 1000000.0f;
    DrawEnvModel(ctx, *skygradientmodel_, gradient_far_matrix_, gradient_color_, order_dist + 10000.0f);
    DrawEnvModel(ctx, *halfspheremodel_, moon_halfsphere_far_matrix_, moon_halfsphere_color_, order_dist);
    DrawEnvModel(ctx, *halfspheremodel_, sun_halfsphere_far_matrix_, sun_halfsphere_color_, order_dist - 10000.0f);
    DrawEnvModel(ctx, *sunmodel_, moon_far_matrix_, moon_color_, order_dist - 20000.0f);
    DrawEnvModel(ctx, *sunmodel_, sun_far_matrix_, sun_color_, order_dist - 30000.0f);
}

void game::view::WorldEnv::DrawEnvModel(const gfx::DrawContext& ctx, const ModelView& model, const FarMatrix& matrix,
                                        const glm::vec4& color, float dist)
{
    gfx::DrawSurfaceCmd cmd{};
    cmd.mesh = model.GetMesh().GetID();
    cmd.transform = &matrix;
    cmd.colors = {&color, 1};
    cmd.dist = dist * dist;

    auto surfaces = model.GetSurfaces();
    for (const auto& surface : surfaces)
    {
        cmd.tri_offset = surface.tri_offset;
        cmd.tri_count = surface.tri_count;
        cmd.material = surface.material->GetID();
        ctx.dlist.AddSurface(cmd);
    }
}
