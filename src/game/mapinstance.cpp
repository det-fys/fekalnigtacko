#include "mapinstance.hpp"

#include <stdexcept>

#include "assets/asset_manager.hpp"

game::MapInstance::MapInstance(collision::DynamicsWorld& world, std::string mapname)
    : world_(world), mapname_(std::move(mapname))
{
    map_ = assets::AssetManager::GetInstance().Get<assets::Map>(mapname_);
    navmesh_set_ = assets::AssetManager::GetInstance().Get<assets::MapNavMeshSet>(mapname_);

    // add basemodel col
    const auto& basemodel = map_->GetBaseModel();
    if (basemodel)
    {
        FarTransform identity;
        basemodel_col_ = std::make_unique<MapObjectCollision>(world_, basemodel, 0, identity, 0);
    }

    // add static objects
    const auto& objs = map_->GetStaticObjects();
    obj_cols_.resize(objs.size());
    for (size_t i = 0; i < objs.size(); ++i)
    {
        SpawnObj(static_cast<net::ObjNum>(i));
    }
}

void game::MapInstance::SpawnObj(net::ObjNum objnum)
{
    if (objnum >= obj_cols_.size())
        throw std::runtime_error("Invalid object number");

    size_t i = static_cast<size_t>(objnum);

    if (obj_cols_[i])
        return; // already spawned

    const auto& objs = map_->GetStaticObjects();
    obj_cols_[i] =
        std::make_unique<MapObjectCollision>(world_, map_->GetObjModels()[objs[i].model_idx],
                                             static_cast<net::ObjNum>(i), objs[i].node.local, MAPOBJ_DESTRUCTIBLE);
}

std::unique_ptr<game::MapObjectCollision> game::MapInstance::DestroyObj(net::ObjNum objnum, const MapObjectBreakInfo& info)
{
    size_t i = static_cast<size_t>(objnum);
    if (i >= obj_cols_.size())
        throw std::runtime_error("Invalid object number");

    auto obj = std::move(obj_cols_[i]);

    if (obj)
    {
        obj->Break(info);
    }

    return obj;
}
