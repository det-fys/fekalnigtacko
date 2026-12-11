#pragma once

#include "gameview/modelview.hpp"
#include "mapgen/resources.hpp"
#include "object.hpp"

namespace edit
{

class Location : public Object
{
public:
    using Super = Object;

    Location(Project& project, const FarMatrix& trans, uint32_t loc_id);

    virtual void Draw(const gfx::DrawContext& ctx) override;
    //virtual void DrawOverlay(const DrawOverlayContext& ctx) override;

    virtual void SetTransform(const FarMatrix& trans) override;
    virtual void Clone(const FarMatrix& trans) override;
    //virtual void Delete() override;

    uint32_t GetLocationTypeID() const { return loc_id_; }

private:
    void UpdateIconMatrix();
    void UpdateAABB();

private:
    uint32_t loc_id_ = mg::INVALID_RES_ID;

    std::shared_ptr<const game::view::ModelView> base_model_;
    std::shared_ptr<const game::view::ModelView> icon_model_;

    FarTransform icon_trans_;
    FarMatrix icon_matrix_;

};

} // namespace edit
