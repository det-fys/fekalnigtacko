#pragma once

#include "collision/object_info.hpp"
#include "net/defs.hpp"
#include "utils/defs.hpp"
#include "collision/dynamicsworld.hpp"

namespace game
{

using MapObjectCollisionFlags = uint32_t;
enum MapObjectCollisionFlag : MapObjectCollisionFlags
{
    MAPOBJ_DESTRUCTIBLE = 1,
};

struct MapObjectBreakInfo
{
    float impulse;
    glm::dvec3 from_pos;
    glm::dvec3 hit_pos;
};

class MapObjectCollision : public collision::ObjectCallback
{
public:
    MapObjectCollision(collision::DynamicsWorld& world, std::shared_ptr<const assets::Model> model, net::ObjNum num,
                       const FarTransform& trans, MapObjectCollisionFlags flags);
    DELETE_COPY_MOVE(MapObjectCollision)

    void Break(const MapObjectBreakInfo& info);

    void GetModelTransform(FarTransform& trans) const;

    const std::shared_ptr<const assets::Model>& GetModel() const { return model_; }
    btRigidBody& GetBtBody() { return *body_; }
    net::ObjNum GetNum() const { return num_; }
    float GetDestroyThreshold() const { return destr_th_; }

    bool no_projectile_collision_ = false;

    virtual ~MapObjectCollision() override;

private:
    collision::DynamicsWorld& world_;
    std::shared_ptr<const assets::Model> model_;
    std::shared_ptr<const collision::TriangleMesh> cmesh_;
    net::ObjNum num_;
    std::unique_ptr<btRigidBody> body_;
    float destr_th_ = 1.0f;
};

} // namespace game
