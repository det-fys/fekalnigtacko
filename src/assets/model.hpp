#pragma once

#include <string>
#include <memory>
#include <optional>

#include "skeleton.hpp"
#include "utils/defs.hpp"
#include "utils/aabb.hpp"
#include "collision/trianglemesh.hpp"
#include "asset_manager.hpp"
#include "material.hpp"
#include "gfx/mesh_desc.hpp"
#include "graph.hpp"

namespace assets
{

struct ModelVertexData
{
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<glm::vec2> uvs;
    std::vector<uint32_t> colors;
    std::vector<gfx::MeshVertexBoneData> bones;
};

struct ModelSurface
{
    std::string name;
    uint32_t tri_offset = 0;
    uint32_t tri_count = 0;
    ModelMaterial material;
};

struct ModelCollisionSurface
{
    uint32_t tri_offset = 0;
    uint32_t tri_count = 0;
    collision::Material material = collision::PM_NONE;
};

enum ModelCollisionShapeType
{
    MODEL_COLLISION_SHAPE_BOX,
    MODEL_COLLISION_SHAPE_SPHERE,
};

struct ModelCollisionShape
{
    ModelCollisionShapeType type;
    glm::vec3 size;
    Transform transform;
};

struct ModelDescriptor
{
    std::shared_ptr<const Skeleton> skeleton;
    ModelVertexData verts;
    std::vector<gfx::MeshTriangle> tris;
    std::vector<ModelSurface> surfaces;
    std::vector<ModelCollisionSurface> col_surfaces;
    collision::Material col_material = collision::PM_NONE;
    std::vector<ModelCollisionShape> col_shapes;
    bool make_convex_hull = false;
    bool make_triangle_mesh = false;
    glm::vec3 col_offset = glm::vec3(0.0f);
    std::map<std::string, std::string> params;
    std::map<std::string, Transform> locations;
    std::vector<std::string> weight_groups;
    std::vector<float> vertex_weights;
    std::map<std::string, Graph> graphs;
    std::vector<glm::vec3> hull_verts;
};

class Model : public Asset
{
public:
    Model(ModelDescriptor desc);

    static std::shared_ptr<Model> Load(const std::string& name);
    static std::shared_ptr<Model> LoadFromFile(const std::string& filename);
    
    const ModelVertexData& GetVertices() const { return vertices_; }
    const std::vector<gfx::MeshTriangle>& GetTriangles() const { return tris_; }
    const std::span<const ModelSurface> GetSurfaces() const { return surfaces_; }
    bool GetSurfaceIndex(const std::string& name, size_t& idx) const;

    const glm::vec3& GetColOffset() const { return col_offset_; }
    const collision::TriangleMesh* GetColMesh() const { return cmesh_.get(); }
    std::shared_ptr<const collision::TriangleMesh> GetColMeshShared() const { return cmesh_; }
    btCollisionShape* GetColShape() const { return cshape_.get(); }
    bool IsColShapeBulletTarget() const { return cshape_is_bullet_target_; }

    const std::shared_ptr<const Skeleton>& GetSkeleton() const { return skeleton_; }
    const AABB3& GetAABB() const { return aabb_; }

    const std::string* GetParam(const std::string& key) const;
    bool GetParamFloat(const std::string& key, float& out) const;
    
    const Transform* GetLocation(const std::string& key) const;

    std::optional<uint32_t> GetWeightGroupIndex(const std::string& name) const;
    std::span<const float> GetVertexWeights(uint32_t vertex_idx) const;

    const Graph* GetGraph(const std::string& name) const;
    
private:
    ModelVertexData vertices_;
    std::vector<gfx::MeshTriangle> tris_;
    std::vector<ModelSurface> surfaces_;
    std::map<std::string, size_t> surface_indices_;
    
    glm::vec3 col_offset_ = glm::vec3(0.0f);
    std::shared_ptr<const collision::TriangleMesh> cmesh_;
    // std::vector<ModelCollisionShape> cshapes_;
    std::vector<std::unique_ptr<btCollisionShape>> subshapes_;
    std::unique_ptr<btCollisionShape> cshape_;
    bool cshape_is_bullet_target_ = false;

    std::shared_ptr<const Skeleton> skeleton_;

    AABB3 aabb_;

    std::map<std::string, std::string> params_;
    std::map<std::string, Transform> locations_;

    std::vector<float> vertex_weights_;
    std::map<std::string, uint32_t> weight_groups_;

    std::map<std::string, Graph> graphs_;
};

}