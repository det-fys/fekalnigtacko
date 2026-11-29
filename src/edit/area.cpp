#include "area.hpp"

#include "utils/math.hpp"
#include "map_project.hpp"
#include "mapgen/chunk_limits.hpp"

edit::Area::Area(Project& project, const FarMatrix& trans) : Super(project, trans)
{
    SetEditable(true);
    InitVertices(trans.position);
}

void edit::Area::DrawOverlay(const DrawOverlayContext& ctx)
{
    Super::DrawOverlay(ctx);

    const bool draw_origin = IsHovered() || IsSelected();
    const bool draw_verts = IsEdited();
    const auto edge_color = (IsHovered() || IsEdited()) ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 127);

    const auto origin = GetTransform().position;

    for (uint32_t i = 0; i < verts_.size(); ++i)
    {
        const auto& v0 = verts_[i];
        const auto& v1 = verts_[(i + 1) % verts_.size()];

        const auto v0_pos = v0.pos + origin;
        const auto v1_pos = v1.pos + origin;

        // annotate edge from active vert that will be split upon cloning
        auto thickness = i == active_vert_idx_ ? 2.0f : 1.0f;

        DrawLineWs(ctx, v0_pos, v1_pos, edge_color, thickness);
    }

    if (draw_verts)
    {
        for (int i = 0; i < verts_.size(); ++i)
        {
            const auto& vert = verts_[i];
            const auto vert_pos = vert.pos + origin;

            glm::vec2 pos;
            if (!GetScreenPos(ctx.viewport, vert_pos, pos))
                return;

            auto color = (i == hover_idx_) ? IM_COL32(255, 255, 0, 255)
                         : vert.selected   ? IM_COL32(0, 255, 0, 255)
                                           : IM_COL32(255, 128, 255, 255);

            ctx.draw_list.AddCircleFilled(ImVec2(pos.x, pos.y), 3.0f, color);
        }
    }
}

void edit::Area::ShowProperties()
{
    Super::ShowProperties();

    // Show area type selection
    auto& res = GetProject().GetResourceSet();
    auto& res_areatypes = res.GetAreaTypes();

    ImGui::Text("Area type:");
    if (ImGui::BeginCombo("##areatype", area_type_id_ == mg::INVALID_RES_ID
                                            ? "-- none --"
                                            : res_areatypes.GetByIndex(area_type_id_).name.c_str()))
    {
        // no area type option
        if (ImGui::Selectable("-- none --", GetAreaTypeID() == mg::INVALID_RES_ID))
        {
            SetAreaTypeID(mg::INVALID_RES_ID);
        }

        for (uint32_t i = 0; i < res_areatypes.Size(); ++i)
        {
            const auto& area_type = res_areatypes.GetByIndex(i);

            bool selected = i == GetAreaTypeID();
            if (ImGui::Selectable(area_type.name.c_str(), selected))
            {
                SetAreaTypeID(i);
            }
        }
        ImGui::EndCombo();
    }

}

void edit::Area::SetTransform(const FarMatrix& trans)
{
    InvalidateChunks(GetAABB());
    Super::SetTransform(trans);
    UpdateAABB();
    InvalidateChunks(GetAABB());
    UpdateActiveMatrix();
}

void edit::Area::InitVertices(const glm::dvec3& pos)
{
    constexpr double init_scale = 10.0;

    verts_.resize(4);
    verts_[0].pos = glm::dvec3(-1.0, -1.0, 0.0) * init_scale;
    verts_[1].pos = glm::dvec3(1.0, -1.0, 0.0) * init_scale;
    verts_[2].pos = glm::dvec3(1.0, 1.0, 0.0) * init_scale;
    verts_[3].pos = glm::dvec3(-1.0, 1.0, 0.0) * init_scale;

    UpdateAABB();
    InvalidateChunks(GetAABB());
}

void edit::Area::UpdateAABB()
{
    constexpr double margin = 1.0;

    auto origin = GetTransform().position;

    AABBD3 aabb{};
    for (const auto& vert : verts_)
        aabb.AddPoint(vert.pos);

    SetAABB(AABB3(aabb.min + origin - margin, aabb.max + origin + margin));
}

void edit::Area::SelectOrDeselectVertex(int vert_idx)
{
    auto& vert = verts_[vert_idx];
    vert.selected = !vert.selected;

    if (vert.selected)
    {
        active_vert_idx_ = vert_idx;
        UpdateActiveMatrix();
    }
    else
    {
        // deselected, pick new active vert if any
        UpdateActiveIndex();
    }
}

void edit::Area::ClearSelection()
{
    for (auto& vert : verts_)
        vert.selected = false;

    active_vert_idx_ = -1;
}

void edit::Area::UpdateActiveIndex()
{
    if (active_vert_idx_ >= verts_.size() || !verts_[active_vert_idx_].selected)
        active_vert_idx_ = -1;

    if (active_vert_idx_ >= 0)
        return;

    for (int i = 0; i < verts_.size(); ++i)
    {
        if (verts_[i].selected)
        {
            active_vert_idx_ = i;
            break;
        }
    }

    UpdateActiveMatrix();
}

void edit::Area::UpdateActiveMatrix()
{
    if (active_vert_idx_ < 0)
        return;

    active_matrix_.position = verts_[active_vert_idx_].pos + GetTransform().position;
}

int edit::Area::RaycastVertex(const glm::dvec3& start, const glm::dvec3& end)
{
    double closest_dist = 10.0;
    int vert_idx = -1;

    for (int i = 0; i < verts_.size(); ++i)
    {
        auto vert_pos = verts_[i].pos + GetTransform().position;
        auto dist = DistancePointToLine(vert_pos, start, end);
        if (dist < closest_dist)
        {
            closest_dist = dist;
            vert_idx = i;
        }
    }

    return vert_idx;
}

void edit::Area::CenterMainTransform()
{
    if (verts_.size() < 3)
        return;

    AABBD3 aabb{};
    for (const auto& vert : verts_)
        aabb.AddPoint(vert.pos);

    auto center = (aabb.min + aabb.max) * 0.5;

    auto trans = GetTransform();
    trans.position += center; //glm::dvec3(center.x, center.y, 0.0);
    SetTransform(trans);

    // fix verts
    for (auto& vert : verts_)
        vert.pos -= center;

    UpdateAABB();
}

void edit::Area::EditModeChanged(bool enabled)
{
    ClearSelection();
    hover_idx_ = -1;

    if (!enabled)
        CenterMainTransform();
}

void edit::Area::EditHover(const glm::dvec3& start, const glm::dvec3& end)
{
    hover_idx_ = RaycastVertex(start, end);
}

void edit::Area::EditMakeSelection(const glm::dvec3& start, const glm::dvec3& end, bool additive)
{
    if (!additive)
        ClearSelection();

    int vert_idx = RaycastVertex(start, end);
    if (vert_idx < 0)
        return;

    SelectOrDeselectVertex(vert_idx);
}

void edit::Area::EditMakeSelection2D(const glm::dvec2& min, const glm::dvec2* max, bool additive)
{
    EditMakeSelection(glm::dvec3(min, 1000.0), glm::dvec3(max ? *max : min, 1000.0), additive);
}

void edit::Area::EditSelectAll()
{
    for (auto& vert : verts_)
        vert.selected = true;

    UpdateActiveIndex();
}

const FarMatrix* edit::Area::EditGetSelectionMatrix()
{
    if (active_vert_idx_ == -1)
        return nullptr;

    return &active_matrix_;
}

void edit::Area::EditApplySelectionTransform(const FarMatrix& delta)
{
    auto offset = delta.position;
    offset.z = 0.0; // keep z at 0

    for (auto& vert : verts_)
    {
        if (vert.selected)
            vert.pos += offset;
    }

    UpdateActiveMatrix();

    InvalidateChunks(GetAABB());
    UpdateAABB();
    InvalidateChunks(GetAABB());
}

void edit::Area::EditClone(const FarMatrix& trans)
{
    if (active_vert_idx_ < 0)
        return;

    if (verts_.size() >= mg::MAX_AREA_VERTS)
        return;

    auto offset = trans.position - GetTransform().position;
    offset.z = 0.0; // keep z at 0
    auto new_idx = active_vert_idx_ + 1;
    auto& vert = *verts_.insert(verts_.begin() + new_idx, verts_[active_vert_idx_]);
    vert.pos = offset;

    ClearSelection();
    SelectOrDeselectVertex(new_idx);

    InvalidateChunks(GetAABB());
}

void edit::Area::EditLink(bool link) {}

void edit::Area::EditDelete()
{
    int can_remove = static_cast<int>(verts_.size()) - 3;

    verts_.erase(std::remove_if(verts_.begin(), verts_.end(),
                                [&can_remove](const AreaVertex& vert) { return vert.selected && (can_remove--) > 0; }),
                 verts_.end());

    UpdateActiveIndex();

    UpdateAABB();
    InvalidateChunks(GetAABB());
}

void edit::Area::SetAreaTypeID(uint32_t area_type_id)
{
    area_type_id_ = area_type_id;
    InvalidateChunks(GetAABB());
}

void edit::Area::SetVertices(std::span<const glm::dvec3> verts)
{
    verts_.clear();
    for (const auto& vert : verts)
    {
        verts_.push_back({vert, false});
    }
    
    CenterMainTransform();
    InvalidateChunks(GetAABB());
}

void edit::Area::GetVertices(std::vector<glm::dvec3>& out_verts) const
{
    auto& origin = GetTransform().position;

    for (const auto& vert : verts_)
    {
        out_verts.push_back(vert.pos + origin);
    }
}
