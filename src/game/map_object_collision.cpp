#include "map_object_collision.hpp"

game::MapObjectCollision::MapObjectCollision(collision::DynamicsWorld& world,
                                             std::shared_ptr<const assets::Model> model, net::ObjNum num,
                                             const FarTransform& trans, MapObjectCollisionFlags flags)
    : world_(world), model_(std::move(model)), num_(num)
{

    // dont use colshape if we dont want to store model ref because the shape could be deleted
    auto cshape = model_->GetColShape();
    auto cmesh = model_->GetColMeshShared();

    const bool destructible = (flags & MAPOBJ_DESTRUCTIBLE) != 0 && cshape != nullptr;

    btVector3 local_inertia(0, 0, 0);
    float mass = 0.0f;
    collision::ObjectFlags oflags = 0;
    bool keep_model_ref = false;

    if (destructible)
    {
        oflags |= collision::OF_DESTRUCTIBLE;
        model_->GetParamFloat("destr_th", destr_th_);

        keep_model_ref = true; // model used in break
    }

    int col_mask = ~collision::OG_STATIC;

    // prefer simple cshape which allow destruction
    if (cshape)
    {
        body_ = std::make_unique<btRigidBody>(
            btRigidBody::btRigidBodyConstructionInfo(mass, nullptr, cshape, local_inertia));

        if (!model_->IsColShapeBulletTarget())
        {
            col_mask &= ~collision::OG_PROJECTILE;
            no_projectile_collision_ = true;
        }
        
        keep_model_ref = true; // need to keep shape alive
    }
    else if (cmesh)
    {
        cmesh_ = cmesh; // keep alive

        body_ = std::make_unique<btRigidBody>(
            btRigidBody::btRigidBodyConstructionInfo(mass, nullptr, cmesh->GetShape(), local_inertia));
    }

    auto offset_trans = trans;
    offset_trans.position += trans.rotation * model_->GetColOffset();

    body_->setWorldTransform(offset_trans.ToBtTransform());

    collision::SetObjectInfo(body_.get(), collision::OT_MAP_OBJECT, oflags, this);

    // world_.GetBtWorld().addRigidBody(body_.get(), btBroadphaseProxy::StaticFilter, btBroadphaseProxy::AllFilter);
    world_.GetBtWorld().addRigidBody(body_.get(), collision::OG_STATIC, col_mask);

    if (!keep_model_ref)
    {
        model_.reset();
    }
}

void game::MapObjectCollision::Break(const MapObjectBreakInfo& info)
{
    if (!body_ || !model_)
        return;

    btCollisionShape* shape = body_->getCollisionShape();
    float mass = 0.0f;
    model_->GetParamFloat("destr_mass", mass); // dont care if not present
    btVector3 local_inertia(0, 0, 0);
    shape->calculateLocalInertia(mass, local_inertia);

    btTransform trans = body_->getWorldTransform();

    // remove old
    world_.GetBtWorld().removeRigidBody(body_.get());
    body_.reset();

    // make new
    body_ =
        std::make_unique<btRigidBody>(btRigidBody::btRigidBodyConstructionInfo(mass, nullptr, shape, local_inertia));
    body_->setWorldTransform(trans);

    collision::SetObjectInfo(body_.get(), collision::OT_UNDEFINED, 0, this);

    int col_mask = collision::OG_ALL;
    if (no_projectile_collision_)
        col_mask &= ~collision::OG_PROJECTILE;

    world_.GetBtWorld().addRigidBody(body_.get(), collision::OG_DEFAULT, col_mask);

    if (info.impulse > 0.0f)
    {
        auto normal = glm::vec3(glm::normalize(info.hit_pos - info.from_pos));
        auto impulse = normal * info.impulse * static_cast<float>(body_->getMass()) * 0.003f;
        body_->applyImpulse(btVector3(impulse.x, impulse.y, impulse.z),
                            btVector3(info.hit_pos.x, info.hit_pos.y, info.hit_pos.z) -
                                body_->getCenterOfMassPosition());
    }
}

void game::MapObjectCollision::GetModelTransform(FarTransform& trans) const
{
    if (!body_ || !model_)
        return;

    trans.SetBtTransform(body_->getWorldTransform());
    trans.position -= trans.rotation * model_->GetColOffset(); // unapply offset
}

game::MapObjectCollision::~MapObjectCollision()
{
    if (body_)
        world_.GetBtWorld().removeRigidBody(body_.get());
}
