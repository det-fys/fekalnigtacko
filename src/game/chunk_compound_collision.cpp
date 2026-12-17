#include "chunk_compound_collision.hpp"

game::ChunkCompoundCollision::ChunkCompoundCollision(btDynamicsWorld& bt_world, const glm::dvec3& chunk_center)
    : bt_world_(bt_world), chunk_center_(chunk_center)
{
}

bool game::ChunkCompoundCollision::AddObject(const assets::Model& model, const FarTransform& trans)
{
    auto col_type = model.GetParam("destr_type");
    if (!col_type)
        return false; // default is "destructible"

    if (*col_type == "none")
        return true; // dont add anywhere

    if (*col_type != "static")
        return false; // only static objects can be added to compound collision

    auto cshape = model.GetColShape();
    if (!cshape)
        return false;

    auto rel_trans = trans;
    rel_trans.position -= chunk_center_; // relative to chunk center
    rel_trans.position += trans.rotation * model.GetColOffset(); // apply offset
    shape_.addChildShape(rel_trans.ToBtTransform(), cshape);
    materials_.push_back(collision::GetShapeMaterial(*cshape));

    return true;
}

bool game::ChunkCompoundCollision::AddToWorld()
{
    if (body_ || shape_.getNumChildShapes() == 0)
        return false;
    
    shape_info_.is_compound = true;
    shape_info_.submaterials = materials_;
    collision::SetShapeInfo(shape_, &shape_info_);
    body_.emplace(0, nullptr, &shape_);
    
    FarTransform trans{};
    trans.position = chunk_center_;
    
    body_->setWorldTransform(trans.ToBtTransform());
    collision::SetObjectInfo(&*body_, collision::OT_UNDEFINED, 0, nullptr);
    bt_world_.addRigidBody(&*body_, collision::OG_STATIC, ~collision::OG_STATIC);

    return true;
}

game::ChunkCompoundCollision::~ChunkCompoundCollision()
{
    if (body_)
    {
        bt_world_.removeRigidBody(&*body_);
    }
}
