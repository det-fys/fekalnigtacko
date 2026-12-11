#include "map_viewport_2d.hpp"

#include <functional>

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>

#include "im/utils.hpp"
#include "map_project.hpp"

edit::MapViewport2D::MapViewport2D(MapEditContext& context)
    : Super("2D viewport", context), controls_(*this, GetProperties().cam_pos_2d, GetProperties().zoom_2d)
{
}

static gfx::CameraParams GetCameraParams(const glm::dvec2& p0, const glm::dvec2& p1, float fov)
{
    gfx::CameraParams cam{};
    glm::dvec2 center = (p0 + p1) * 0.5;

    double height = std::abs(p1.y - p0.y);
    float half_fov_radians = glm::radians(fov * 0.5f);
    float distance = (height * 0.5f) / std::tan(half_fov_radians);
    cam.eye = glm::dvec3(center.x, center.y, distance);

    cam.dir = glm::vec3(0.0f, 0.0f, -1.0f);
    cam.up = glm::vec3(0.0f, 1.0f, 0.0f);
    cam.fov = fov * 2.0f; // TODO: fix incorrect fov calculation in renderers

    return cam;
}

void edit::MapViewport2D::Update()
{
    controls_.Update();

    // update cam
    auto cam_params = GetCameraParams(controls_.GetPosWsP0(), controls_.GetPosWsP1(), GetProperties().cam_fov_2d);
    cam_params.eye.z += GetContext().project ? GetContext().project->GetTerrainHeight(cam_params.eye) : 0.0;
    SetCameraParams(cam_params);

    auto half_size_ws = glm::vec2(controls_.GetSizeWs()) * 0.5f;
    auto proj = glm::ortho(-half_size_ws.x, half_size_ws.x, -half_size_ws.y, half_size_ws.y, -1000.0f, 1000.0f);
    auto view = glm::lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    auto center_ws = glm::dvec3((controls_.GetPosWsP0() + controls_.GetPosWsP1()) * 0.5, 1000.0);
    SetOverlayMatrices(view, proj, center_ws);

    Super::Update();

    // make world space aabb for current view
    aabb_ = AABB2();
    aabb_.AddPoint(controls_.GetPosWsP0());
    aabb_.AddPoint(controls_.GetPosWsP1());

    if (!GetContext().project)
    {
        return;
    }

    auto& project = *GetContext().project;

    if (!IsContextMenuShown() && IsHovered())
    {
        new_obj_pos_ = controls_.GetMousePosWs();
    }
}

void edit::MapViewport2D::Draw(ImDrawList& draw_list)
{
    Super::Draw(draw_list);

    // draw rect at world space (0, 0) to (100, 100)
    // draw_list.AddRect(im::VecToImGui(controls_.WsToCanvas(glm::vec2(0.0f, 0.0f))),
    //                  im::VecToImGui(controls_.WsToCanvas(glm::vec2(100.0f, 100.0f))), IM_COL32(255, 0, 0, 255));

    // draw world origin
    if (aabb_.CollidesWith(AABB2(glm::vec2(-5.0f, -5.0f), glm::vec2(5.0f, 5.0f))))
    {
        draw_list.AddCircleFilled(im::VecToImGui(controls_.WsToCanvas(glm::vec2(0.0f, 0.0f))), 5.0f,
                                  IM_COL32(255, 255, 0, 255));
    }

    // draw 3d camera
    auto& cam_pos = GetProperties().cam_pos_3d;
    if (aabb_.CollidesWith(AABB2(glm::vec2(cam_pos.x - 5.0f, cam_pos.y - 5.0f), glm::vec2(cam_pos.x + 5.0f, cam_pos.y + 5.0f))))
    {
        auto cam_yaw = -GetProperties().cam_yaw_3d + glm::radians(90.0f);
        constexpr float cam_fov = 90.0f;
        auto cam_edge0_angle = cam_yaw + glm::radians(cam_fov * 0.5f);
        auto cam_edge1_angle = cam_yaw - glm::radians(cam_fov * 0.5f);

        constexpr float CAM_LINE_LENGTH = 10.0f;

        auto cam_edge0 = glm::dvec2(cam_pos.x + std::cos(cam_edge0_angle) * CAM_LINE_LENGTH,
                                    cam_pos.y + std::sin(cam_edge0_angle) * CAM_LINE_LENGTH);
        auto cam_edge1 = glm::dvec2(cam_pos.x + std::cos(cam_edge1_angle) * CAM_LINE_LENGTH,
                                    cam_pos.y + std::sin(cam_edge1_angle) * CAM_LINE_LENGTH);

        constexpr uint32_t CAM_COLOR = IM_COL32(5, 50, 200, 255);

        draw_list.AddLine(im::VecToImGui(controls_.WsToCanvas(glm::vec2(cam_pos.x, cam_pos.y))),
                          im::VecToImGui(controls_.WsToCanvas(cam_edge0)), CAM_COLOR, 2.0f);

        draw_list.AddLine(im::VecToImGui(controls_.WsToCanvas(glm::vec2(cam_pos.x, cam_pos.y))),
                          im::VecToImGui(controls_.WsToCanvas(cam_edge1)), CAM_COLOR, 2.0f);

        draw_list.AddCircleFilled(im::VecToImGui(controls_.WsToCanvas(glm::vec2(cam_pos.x, cam_pos.y))), 5.0f,
                                  CAM_COLOR);
    
        
    }

    DrawChunks(draw_list);
}

static void ShowStaticModelsMenu(const mg::StaticObjectModelDir& dir, std::function<void(uint32_t)> cb)
{
    for (const auto& subdir : dir.subdirs)
    {
        if (ImGui::BeginMenu(subdir.first.c_str()))
        {
            ShowStaticModelsMenu(subdir.second, cb);
            ImGui::EndMenu();
        }
    }

    for (const auto& model : dir.models)
    {
        if (ImGui::MenuItem(model.first.c_str()))
        {
            cb(model.second);
        }
    }
}

void edit::MapViewport2D::ShowContextMenuContent()
{
    Super::ShowContextMenuContent();

    if (!GetContext().project)
        return;

    auto& project = *GetContext().project;

    if (ContextMenuItem("Duplicate", "Space", ImGuiKey_Space, project.HasSelection()))
    {
        project.CloneSelection(new_obj_pos_);
    }

    if (IsContextMenuShown())
        ImGui::SeparatorText("camera");

    if (ContextMenuItem("Move 3D camera here", "F", ImGuiKey_F))
    {
        auto& props = GetProperties();
        props.cam_pos_3d = glm::dvec3(new_obj_pos_, project.GetTerrainHeight(new_obj_pos_) + 10.0);
    }

    if (!IsContextMenuShown())
        return;

    ImGui::SeparatorText("add static object");

    ShowStaticModelsMenu(project.GetResourceSet().GetStaticModelsRoot(),
                         [&](uint32_t model_id) { project.AddStaticObject(new_obj_pos_, model_id); });

    ImGui::SeparatorText("add other");

    if (ImGui::MenuItem("add waypoint"))
    {
        project.AddWaypoint(new_obj_pos_);
    }

    if (ImGui::MenuItem("add area"))
    {
        project.AddArea(new_obj_pos_);
    }

    if (ImGui::BeginMenu("add location"))
    {
        auto& loc_types = project.GetResourceSet().GetLocationTypes();
        for (uint32_t i = 0; i < loc_types.Size(); ++i)
        {
            const auto& loc_type = loc_types.GetByIndex(i);
            if (ImGui::MenuItem(loc_type.name.c_str()))
            {
                project.AddLocation(new_obj_pos_, i);
            }
        }
        ImGui::EndMenu();
    }
}

void edit::MapViewport2D::DrawChunks(ImDrawList& draw_list)
{
    if (!GetContext().project)
        return;

    const auto& project = *GetContext().project;
    const auto& map_cfg = project.GetMapConfig();

    auto half_chunks = static_cast<int>(map_cfg.chunks / 2);
    auto [min_chunk, max_chunk] = mg::GetChunkRange(map_cfg, AABBD2(aabb_.min, aabb_.max));

    auto grid_color = IM_COL32(255, 255, 255, 128);

    auto x0 = glm::max(GetCanvasP0().x, controls_.WsToCanvas(glm::vec2(-half_chunks * map_cfg.chunk_size_m, 0.0f)).x);
    auto x1 = glm::min(GetCanvasP0().x + GetCanvasSize().x, controls_.WsToCanvas(glm::vec2(half_chunks * map_cfg.chunk_size_m, 0.0f)).x);
    for (int chunk_y = min_chunk.y; chunk_y <= max_chunk.y; ++chunk_y)
    {
        auto y_ws = chunk_y * map_cfg.chunk_size_m;
        auto y = controls_.WsToCanvas(glm::vec2(0.0f, y_ws)).y;

        draw_list.AddLine(ImVec2(x0, y), ImVec2(x1, y), grid_color);
    }

    auto y0 = glm::max(GetCanvasP0().y, controls_.WsToCanvas(glm::vec2(0.0f, -half_chunks * map_cfg.chunk_size_m)).y);
    auto y1 = glm::min(GetCanvasP0().y + GetCanvasSize().y, controls_.WsToCanvas(glm::vec2(0.0f, half_chunks * map_cfg.chunk_size_m)).y);
    for (int chunk_x = min_chunk.x; chunk_x <= max_chunk.x; ++chunk_x)
    {
        auto x_ws = chunk_x * map_cfg.chunk_size_m;
        auto x = controls_.WsToCanvas(glm::vec2(x_ws, 0.0f)).x;
        draw_list.AddLine(ImVec2(x, y0), ImVec2(x, y1), grid_color);
    }

    for (int chunk_y = min_chunk.y; chunk_y <= max_chunk.y; ++chunk_y)
    {
        for (int chunk_x = min_chunk.x; chunk_x <= max_chunk.x; ++chunk_x)
        {
            DrawChunk(draw_list, glm::ivec2(chunk_x, chunk_y));
        }
    }
}

void edit::MapViewport2D::DrawChunk(ImDrawList& draw_list, const glm::ivec2& coord)
{
    const auto& properties = GetProperties();
    const auto& project = *GetContext().project;
    const auto& chunks = project.GetChunks();

    if (properties.draw_chunk_state)
    {
        auto state = project.GetChunkState(coord);
        DrawChunkState(draw_list, coord, state);
    }

    auto it = chunks.find(coord);

    if (it == chunks.end())
        return;

    const auto& chunk = it->second;

    if (properties.draw_chunk_mesh)
    {
        DrawChunkMesh(draw_list, coord, chunk);
    }
}

void edit::MapViewport2D::DrawChunkState(ImDrawList& draw_list, const glm::ivec2& coord, mg::ChunkState state)
{
    if (state == mg::CHUNK_STATE_NONE)
        return;

    uint32_t color = state == mg::CHUNK_STATE_READY         ? IM_COL32(0, 255, 0, 64)
                     : state == mg::CHUNK_STATE_IN_PROGRESS ? IM_COL32(255, 165, 0, 64)
                                                            : IM_COL32(255, 0, 0, 64);

    auto chunk_size_m = GetContext().project->GetMapConfig().chunk_size_m;

    draw_list.AddRectFilled(
        im::VecToImGui(controls_.WsToCanvas(glm::vec2(coord.x * chunk_size_m, coord.y * chunk_size_m))),
        im::VecToImGui(controls_.WsToCanvas(glm::vec2((coord.x + 1) * chunk_size_m, (coord.y + 1) * chunk_size_m))),
        color);
}

void edit::MapViewport2D::DrawChunkMesh(ImDrawList& draw_list, const glm::ivec2& coord, const ProjectChunkData& chunk)
{
    auto color = (coord.x + coord.y) % 2 == 0 ? IM_COL32(128, 0, 0, 255) : IM_COL32(0, 0, 128, 255);
    auto color2 = (coord.x + coord.y) % 2 == 0 ? IM_COL32(128, 0, 0, 32) : IM_COL32(0, 0, 128, 32);

    // draw tris
    for (const auto& [i0, i1, i2] : chunk.vis_tris)
    {
        auto p0 = glm::dvec2(chunk.vis_verts[i0]) + chunk.center;
        auto p1 = glm::dvec2(chunk.vis_verts[i1]) + chunk.center;
        auto p2 = glm::dvec2(chunk.vis_verts[i2]) + chunk.center;

        draw_list.AddTriangleFilled(im::VecToImGui(controls_.WsToCanvas(p0)), im::VecToImGui(controls_.WsToCanvas(p1)),
                                    im::VecToImGui(controls_.WsToCanvas(p2)), color2);
    }

    // draw mesh edges
    for (const auto& [i0, i1] : chunk.vis_edges)
    {
        auto p0 = glm::dvec2(chunk.vis_verts[i0]) + chunk.center;
        auto p1 = glm::dvec2(chunk.vis_verts[i1]) + chunk.center;

        draw_list.AddLine(im::VecToImGui(controls_.WsToCanvas(p0)), im::VecToImGui(controls_.WsToCanvas(p1)), color);
    }

}
