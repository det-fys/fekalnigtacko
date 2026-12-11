#include "location.hpp"

#include "assets/asset_manager.hpp"
#include "map_project.hpp"

edit::Location::Location(Project& project, const FarMatrix& trans, uint32_t loc_id)
    : Super(project, trans), loc_id_(loc_id)
{

    const auto& loc_type = project.GetResourceSet().GetLocationTypes().GetByIndex(loc_id);

    const char* base_model_name = "marker_base";
    base_model_ = assets::AssetManager::GetInstance().Get<game::view::ModelView>(base_model_name);
    if (!loc_type.display_name.empty())
    {
        icon_model_ = assets::AssetManager::GetInstance().Get<game::view::ModelView>(loc_type.display_name);
    }

    icon_trans_.position = glm::vec3(0.0f, 0.0f, 1.0f);
    UpdateIconMatrix();
    UpdateAABB();
}

void edit::Location::Draw(const gfx::DrawContext& ctx)
{
    base_model_->Draw(ctx, GetTransform(), {});

    if (icon_model_)
    {
        icon_model_->Draw(ctx, icon_matrix_, {});
    }
}

void edit::Location::SetTransform(const FarMatrix& trans)
{
    Super::SetTransform(trans);
    UpdateIconMatrix();
    UpdateAABB();
}

void edit::Location::Clone(const FarMatrix& trans)
{
    GetProject().AddLocation(trans, loc_id_);
}

void edit::Location::UpdateIconMatrix()
{
    icon_matrix_ = GetTransform() * icon_trans_.ToFarMatrix();
}

void edit::Location::UpdateAABB()
{
    auto& pos = GetTransform().position;
    constexpr double half_extent = 2.0;
    SetAABB(AABB3(pos - half_extent, pos + half_extent));
}
