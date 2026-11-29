#pragma once

#include "object.hpp"

#include "mapgen/resources.hpp"

namespace edit
{

struct AreaVertex
{
    glm::dvec3 pos{0.0};
    bool selected = false;
};

class Area : public Object
{
public:
    using Super = Object;

    Area(Project& project, const FarMatrix& trans);

    virtual void DrawOverlay(const DrawOverlayContext& ctx) override;
    virtual void ShowProperties() override;

    virtual void SetTransform(const FarMatrix& trans) override;
    //virtual void Clone(const FarMatrix& trans) override;
    //virtual void Link(Object& other, bool link) override;

    // virtual void Delete() override;

    // edit mode
    virtual void EditModeChanged(bool enabled) override;
    virtual void EditHover(const glm::dvec3& start, const glm::dvec3& end) override;
    virtual void EditMakeSelection(const glm::dvec3& start, const glm::dvec3& end, bool additive) override;
    virtual void EditMakeSelection2D(const glm::dvec2& min, const glm::dvec2* max, bool additive) override;
    virtual void EditSelectAll() override;
    virtual const FarMatrix* EditGetSelectionMatrix() override;
    virtual void EditApplySelectionTransform(const FarMatrix& delta) override;
    virtual void EditClone(const FarMatrix& trans) override;
    virtual void EditLink(bool link) override;
    virtual void EditDelete() override;

    // area
    void SetAreaTypeID(uint32_t area_type_id);
    uint32_t GetAreaTypeID() const { return area_type_id_; }

    void SetVertices(std::span<const glm::dvec3> verts);
    void GetVertices(std::vector<glm::dvec3>& out_verts) const;

private:
    void InitVertices(const glm::dvec3& pos);
    void UpdateAABB();

    void SelectOrDeselectVertex(int vert_idx);
    void ClearSelection();
    void UpdateActiveIndex();
    void UpdateActiveMatrix();

    int RaycastVertex(const glm::dvec3& start, const glm::dvec3& end);

    void CenterMainTransform();

private:
    std::vector<AreaVertex> verts_;
    int hover_idx_ = -1;

    int active_vert_idx_ = -1;
    FarMatrix active_matrix_{1.0};

    uint32_t area_type_id_ = mg::INVALID_RES_ID;
};

} // namespace edit