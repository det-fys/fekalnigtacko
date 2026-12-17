#pragma once

#include <optional>

#include "assets/model.hpp"
#include "collision/object_info.hpp"
#include "utils/defs.hpp"

namespace game
{

class ChunkCompoundCollision
{
public:
    ChunkCompoundCollision(btDynamicsWorld& bt_world, const glm::dvec3& chunk_center);
    DELETE_COPY_MOVE(ChunkCompoundCollision)

    // does not keep model shape alive -> model must be kept alive by caller!!
    bool AddObject(const assets::Model& model, const FarTransform& trans);

    bool AddToWorld();

    ~ChunkCompoundCollision();

private:
    btDynamicsWorld& bt_world_;
    glm::dvec3 chunk_center_;
    
    btCompoundShape shape_;
    collision::ShapeInfo shape_info_;
    std::vector<collision::Material> materials_;

    std::optional<btRigidBody> body_;
};



}