#include "map_project.hpp"

#include <algorithm>
#include <set>
#include <tuple>

#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/string_cast.hpp>

#include "assets/asset_manager.hpp"
#include "im/utils.hpp"
#include "gameview/chunk_manager_client.hpp"
#include "map_viewport.hpp"
#include "object.hpp"
#include "static_object.hpp"
#include "mapgen/map_layout_file.hpp"
#include "mapgen/map_layout_sync.hpp"

edit::Project::Project(MapEditProperties& properties)
    : properties_(properties), mg_res_(assets::AssetManager::GetInstance().Get<mg::ResourceSet>("resources")),
      path_gen_(*mg_res_)
{
    SetupChunks();
}

edit::Project::Project(MapEditProperties& properties, const std::string& name, const std::string& file_name)
    : Project(properties)
{
    SetName(name, file_name);
    Load(file_name_);
}

bool edit::Project::Save()
{
    if (file_name_.empty())
        return false;

    Save(file_name_);
    return true;
}

void edit::Project::SetName(const std::string& name, const std::string& file_name)
{
    name_ = name;
    file_name_ = file_name;
}

void edit::Project::Update()
{
    UpdateChunks();
}

void edit::Project::Draw(const gfx::DrawContext& ctx)
{
    for (auto& obj : all_objs_)
    {
        if (!ctx.frustum.IsAABBVisible(obj->GetAABB()))
            continue;

        obj->Draw(ctx);
    }

    if (chunk_manager_)
        chunk_manager_->Draw(ctx);

    world_env_.SetDayTime(properties_.day_time);

    if (properties_.draw_world_env)
        world_env_.Draw(ctx);
}

gfx::Environment edit::Project::GetSceneEnvironment()
{
    // gfx::Environment env{};
    // env.clear_color = glm::vec3(0.3f);
    // env.ambient_light = glm::vec3(1.0f);
    // return env;

    return world_env_.GetEnv();
}

float edit::Project::GetMapChunkSize()
{
    return map_config_.chunk_size_m;
}

void edit::Project::DrawOverlay(const DrawOverlayContext& ctx)
{
    for (auto& obj : all_objs_)
    {
        if (!ctx.viewport.GetFrustum().IsAABBVisible(obj->GetAABB()))
            continue;

        obj->DrawOverlay(ctx);
    }
}

void edit::Project::ShowSelectionProperties()
{
    if (selection_.empty())
    {
        ImGui::Text("nothing selected");
        return;
    }

    auto& selected_obj = *selection_.front().obj;
    selected_obj.ShowProperties();
}

float edit::Project::GetTerrainHeight(const glm::dvec2& pos) const
{
    if (!height_sampler_)
        return 0.0f;

    return height_sampler_->Get(pos);
}

void edit::Project::AddStaticObject(const FarMatrix& trans, uint32_t model_id)
{
    ClearSelection(); // to avoid invalid pointers
    auto& obj = static_objs_.emplace_back(*this, trans, model_id);
    NewObjectAdded(obj);
}

void edit::Project::AddStaticObject(const glm::dvec2& pos, uint32_t model_id)
{
    AddStaticObject(GetNewObjectTransform(pos), model_id);
}

edit::Waypoint* edit::Project::AddWaypoint(const FarMatrix& trans)
{
    ClearSelection(); // to avoid invalid pointers
    auto id = utils::AllocNum(waypoints_, last_waypoint_id_);
    if (!id)
    {
        return nullptr; // max waypoints reached - should never happen
    }

    auto& wp = waypoints_.emplace(id, Waypoint(*this, trans, id)).first->second;
    NewObjectAdded(wp);
    return &wp;
}

edit::Waypoint* edit::Project::AddWaypoint(const glm::dvec2& pos)
{
    return AddWaypoint(GetNewObjectTransform(pos));
}

edit::Area* edit::Project::AddArea(const FarMatrix& trans)
{
    ClearSelection();
    auto& area = areas_.emplace_back(*this, trans);
    NewObjectAdded(area);
    return &area;
}

edit::Area* edit::Project::AddArea(const glm::dvec2& pos)
{
    return AddArea(GetNewObjectTransform(pos));
}

edit::Location* edit::Project::AddLocation(const FarMatrix& trans, uint32_t loc_id)
{
    ClearSelection();
    auto& loc = locations_.emplace_back(*this, trans, loc_id);
    NewObjectAdded(loc);
    return &loc;
}

edit::Location* edit::Project::AddLocation(const glm::dvec2& pos, uint32_t loc_id)
{
    return AddLocation(GetNewObjectTransform(pos), loc_id);
}

edit::Waypoint* edit::Project::GetWaypoint(WaypointID id)
{
    if (id == 0)
        return nullptr;

    auto it = waypoints_.find(id);
    return (it != waypoints_.end()) ? &it->second : nullptr;
}

void edit::Project::SetHover(const glm::dvec3& start, const glm::dvec3& end)
{
    Object* hovered_obj = nullptr;

    if (!edited_obj_)
    {
        hovered_obj = ObjectRaycast(start, end);
    }
    else
    {
        edited_obj_->EditHover(start, end);
    }

    for (auto& obj : all_objs_)
    {
        obj->SetHovered(obj == hovered_obj);
    }
}

void edit::Project::MakeSelection(const glm::dvec3& start, const glm::dvec3& end, bool additive)
{
    if (edited_obj_)
    {
        edited_obj_->EditMakeSelection(start, end, additive);
        return;
    }

    auto obj = ObjectRaycast(start, end);
    SelectOrDeselect({&obj, static_cast<size_t>(obj ? 1 : 0)}, additive, true);
}

void edit::Project::MakeSelection2D(const glm::dvec2& min, const glm::dvec2* max, bool additive)
{
    if (edited_obj_)
    {
        edited_obj_->EditMakeSelection2D(min, max, additive);
        return;
    }

    if (!max)
    {
        MakeSelection(glm::dvec3(min, 1000.0), glm::dvec3(min, 1000.0), additive);
        return;
    }

    const AABB3 selection_aabb{
        glm::vec3(min, -1000.0),
        glm::vec3(*max, 1000.0),
    };

    temp_objs_.clear();

    for (auto& obj : all_objs_)
    {
        if (!selection_aabb.CollidesWith(obj->GetAABB()))
            continue;

        temp_objs_.push_back(obj);
    }

    SelectOrDeselect(temp_objs_, true, false);
}

void edit::Project::SelectAll()
{
    if (edited_obj_)
    {
        edited_obj_->EditSelectAll();
        return;
    }

    SelectOrDeselect(all_objs_, true, false);
}

bool edit::Project::HasSelection() const
{
    if (edited_obj_)
    {
        return edited_obj_->EditGetSelectionMatrix() != nullptr;
    }

    return !selection_.empty();
}

const FarMatrix* edit::Project::GetSelectionMatrix() const
{
    if (edited_obj_)
    {
        return edited_obj_->EditGetSelectionMatrix();
    }

    if (selection_.empty())
        return nullptr;

    return &selection_.front().obj->GetTransform();
}

void edit::Project::ApplySelectionTransform(const FarMatrix& delta)
{
    if (edited_obj_)
    {
        edited_obj_->EditApplySelectionTransform(delta);
        return;
    }

    if (selection_.empty())
        return;

    auto& first_entry = selection_.front();
    auto& first_obj = *first_entry.obj;

    auto first_trans = delta * first_obj.GetTransform();
    first_trans.NormalizeBasis();

    first_obj.SetTransform(SnapTransform(first_trans));

    for (uint32_t i = 1; i < selection_.size(); ++i)
    {
        auto& entry = selection_[i];
        auto& obj = entry.obj;
        obj->SetTransform(SnapTransform(first_trans * entry.offset));
    }
}

void edit::Project::CloneSelection(const FarMatrix& trans)
{
    if (edited_obj_)
    {
        edited_obj_->EditClone(trans);
        return;
    }

    if (selection_.empty())
        return;

    // currently can only clone a single obj due to selection invalidation issues
    selection_[0].obj->Clone(trans);
}

void edit::Project::CloneSelection(const glm::dvec2& pos)
{
    CloneSelection(GetNewObjectTransform(pos));
}

void edit::Project::LinkSelection(bool link)
{
    if (edited_obj_)
    {
        edited_obj_->EditLink(link);
        return;
    }

    if (selection_.size() < 2)
        return;

    selection_[0].obj->Link(*selection_[1].obj, link);
}

void edit::Project::ClearSelection()
{
    SetEditedObject(nullptr);

    for (auto& entry : selection_)
    {
        entry.obj->SetSelected(false);
    }

    selection_.clear();
}

void edit::Project::DeleteSelection()
{
    if (edited_obj_)
    {
        edited_obj_->EditDelete();
        return;
    }

    // notify objects that they are being deleted
    for (auto obj : all_objs_)
    {
        if (obj->IsSelected())
            obj->Delete();
    }

    // remove selected static objects
    static_objs_.erase(std::remove_if(static_objs_.begin(), static_objs_.end(),
                                      [](const StaticObject& obj) { return obj.IsSelected(); }),
                       static_objs_.end());

    // remove selected waypoints
    for (auto it = waypoints_.begin(); it != waypoints_.end();)
    {
        if (it->second.IsSelected())
            it = waypoints_.erase(it);
        else
            ++it;
    }

    // remove selected areas
    areas_.erase(std::remove_if(areas_.begin(), areas_.end(), [](const Area& area) { return area.IsSelected(); }),
                 areas_.end());

    // remove selected locations
    locations_.erase(
        std::remove_if(locations_.begin(), locations_.end(), [](const Location& loc) { return loc.IsSelected(); }),
        locations_.end());

    // clear selection list
    selection_.clear();

    UpdateAllObjectsList();
}

void edit::Project::ToggleEditMode()
{
    if (edited_obj_)
    {
        SetEditedObject(nullptr);
        return;
    }

    if (selection_.empty())
        return;

    auto obj = selection_.front().obj;
    if (!obj->IsEditable())
        return;

    SetEditedObject(obj);
}

void edit::Project::InvalidateChunk(const glm::ivec2& chunk_pos)
{
    map_valid_ = false; // regen junctions & paths

    if (chunk_manager_)
        chunk_manager_->InvalidateChunk(chunk_pos);

}

mg::MapLayout edit::Project::GetMapLayout() const
{
    mg::MapLayout map{};
    map.cfg = map_config_;

    // static objs
    for (const auto& obj : static_objs_)
    {
        auto& mgobj = map.objs.emplace_back();
        mgobj.trans = obj.GetTransform();
        mgobj.model_id = obj.GetModelID();
    }

    // waypoints
    for (const auto& [id, waypoint] : waypoints_)
    {
        auto& node = map.nodes[id];
        node.pos = waypoint.GetPosition();
        node.mesh_id = waypoint.GetMeshID();

        for (uint32_t i = 0; i < 4; ++i)
        {
            node.links[i] = waypoint.GetLink(i);
        }
    }

    // areas
    for (const auto& area : areas_)
    {
        auto& mgarea = map.areas.emplace_back();
        area.GetVertices(mgarea.verts);
        mgarea.area_type_id = area.GetAreaTypeID();
    }

    // locations
    for (const auto& loc : locations_)
    {
        auto& mgloc = map.locations.emplace_back();
        mgloc.trans = loc.GetTransform();
        mgloc.loc_id = loc.GetLocationTypeID();
    }

    return map;
}

void edit::Project::GetChunkParams(mg::ChunkParams& params)
{
    UpdateMapAndPaths();

    auto map_chunk = map_chunkizer_.GetChunkLayout(params.coord);
    if (map_chunk)
    {
        // encode and decode to ensure the same quantization as when sending over net
        params.layout = mg::ReencodeMapLayoutChunk(chunk_layout_buffer_, *map_chunk, *mg_res_);
    }
}

void edit::Project::Load(const std::string& file_name)
{
    SetMapLayout(mg::LoadMapLayout(file_name, *mg_res_));
}

void edit::Project::Save(const std::string& file_name)
{
    mg::SaveMapLayout(file_name, *mg_res_, GetMapLayout());
}

void edit::Project::SetMapLayout(const mg::MapLayout& map)
{
    static_objs_.clear();
    waypoints_.clear();
    areas_.clear();
    locations_.clear();

    // OBJS
    for (const auto& obj : map.objs)
    {
        static_objs_.emplace_back(*this, obj.trans, obj.model_id);
    }

    // NODES
    for (const auto& [id, node] : map.nodes)
    {
        auto& wp = waypoints_.emplace(id, Waypoint(*this, node.pos, id)).first->second;

        // links
        for (uint32_t i = 0; i < 4; ++i)
        {
            wp.SetLink(i, node.links[i]);
        }

        // mesh id
        wp.SetMeshID(node.mesh_id);
    }

    // AREAS
    for (const auto& area : map.areas)
    {
        auto& area_obj = areas_.emplace_back(*this, FarMatrix(1.0f));
        area_obj.SetAreaTypeID(area.area_type_id);
        area_obj.SetVertices(area.verts);
    }

    // LOCATIONS
    for (const auto& loc : map.locations)
    {
        auto& loc_obj = locations_.emplace_back(*this, loc.trans, loc.loc_id);
    }

    UpdateAllObjectsList();
}

void edit::Project::Select(Object& obj)
{
    SetEditedObject(nullptr); // clear edit mode when selecting a new obj

    if (obj.IsSelected())
        return;

    obj.SetSelected(true);

    auto selection_matrix = GetSelectionMatrix();
    auto offset = selection_matrix ? selection_matrix->Invert() * obj.GetTransform() : FarMatrix(1.0);

    selection_.emplace_back(&obj, offset);
}

void edit::Project::Deselect(Object& obj, bool fix_list)
{
    if (!obj.IsSelected())
        return;

    obj.SetSelected(false);

    if (fix_list)
        FixSelectionList();
}

void edit::Project::SelectOrDeselect(std::span<Object*> objs, bool additive, bool allow_deselect)
{
    if (!additive)
        ClearSelection();

    bool any_deselected = false;

    for (auto* obj : objs)
    {
        if (obj->IsSelected())
        {
            if (allow_deselect)
            {
                Deselect(*obj, false);
                any_deselected = true;
            }
        }
        else
        {
            Select(*obj);
        }
    }

    if (any_deselected)
        FixSelectionList();
}

void edit::Project::FixSelectionList()
{
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [](const SelectionListEntry& entry) { return !entry.obj->IsSelected(); }),
                     selection_.end());
}

FarMatrix edit::Project::GetNewObjectTransform(const glm::dvec2& pos) const
{
    return FarMatrix(glm::dvec3(pos, GetTerrainHeight(pos)));
}

FarMatrix edit::Project::SnapTransform(const FarMatrix& trans) const
{
    if (!properties_.snap_to_terrain_height)
        return trans;

    auto new_trans = trans;
    new_trans.position.z = GetTerrainHeight(trans.position);
    return new_trans;
}

void edit::Project::NewObjectAdded(Object& obj)
{
    UpdateAllObjectsList();

    // select the new object
    Select(obj);
}

void edit::Project::UpdateAllObjectsList()
{
    all_objs_.clear();

    for (auto& obj : static_objs_)
    {
        all_objs_.emplace_back(&obj);
    }

    for (auto& [id, obj] : waypoints_)
    {
        all_objs_.emplace_back(&obj);
    }

    for (auto& obj : areas_)
    {
        all_objs_.emplace_back(&obj);
    }

    for (auto& obj : locations_)
    {
        all_objs_.emplace_back(&obj);
    }
}

static bool LineVsAABB(const glm::dvec3& start, const glm::dvec3& end, const AABB3& aabb)
{
    glm::dvec3 dir = end - start;

    auto aabb_min = glm::dvec3(aabb.min);
    auto aabb_max = glm::dvec3(aabb.max);

    // Initialize bounds to the line segment [0.0 (start), 1.0 (end)]
    double tmin = 0.0;
    double tmax = 1.0;

    for (int i = 0; i < 3; ++i)
    {
        // If the line is parallel to the slab, handle carefully to avoid division by zero
        if (std::abs(dir[i]) < 1e-6)
        {
            // If the segment's origin is completely outside the parallel slab, it's a miss
            if (start[i] < aabb_min[i] || start[i] > aabb_max[i])
            {
                return false;
            }
        }
        else
        {
            double inv_dir = 1.0 / dir[i];
            double t1 = (aabb_min[i] - start[i]) * inv_dir;
            double t2 = (aabb_max[i] - start[i]) * inv_dir;

            if (t1 > t2)
            {
                std::swap(t1, t2);
            }

            if (t1 > tmin)
                tmin = t1;
            if (t2 < tmax)
                tmax = t2;

            // If the valid interval becomes empty, there is no intersection
            if (tmin > tmax)
            {
                return false;
            }
        }
    }

    return true;
}

static double Distance2ToAABB(const glm::dvec3& point, const AABB3& aabb)
{
    glm::dvec3 closest = glm::clamp(point, glm::dvec3(aabb.min), glm::dvec3(aabb.max));
    glm::dvec3 d = point - closest;
    return glm::dot(d, d);
}

edit::Object* edit::Project::ObjectRaycast(const glm::dvec3& start, const glm::dvec3& end)
{
    auto nearest_dist2 = std::numeric_limits<double>().max();
    Object* nearest_obj = nullptr;

    for (auto& obj : all_objs_)
    {
        const auto& aabb = obj->GetAABB();

        if (!LineVsAABB(start, end, aabb))
            continue;

        auto dist2 = Distance2ToAABB(start, aabb);
        if (dist2 > nearest_dist2)
            continue;

        nearest_obj = obj;
        nearest_dist2 = dist2;
    }

    return nearest_obj;
}

void edit::Project::SetEditedObject(Object* obj)
{
    if (edited_obj_ == obj)
        return;

    edited_obj_ = obj;

    for (auto& o : all_objs_)
    {
        o->SetEdited(o == obj);
    }
}

void edit::Project::SetupChunks()
{
    height_sampler_.emplace(map_config_);
    chunk_manager_.emplace(mg_res_, map_config_, *this);
}

void edit::Project::UpdateChunks()
{
    constexpr std::array<double, 4> lod_distances = { 250.0, 500.0, 1000.0, 2000.0 };

    chunk_manager_->BeginFrame(chunk_gen_time_);
    chunk_manager_->RequestArea(properties_.cam_pos_3d, lod_distances);
    chunk_manager_->EndFrame();

    chunk_gen_time_ += 1000; // TODO
}

void edit::Project::UpdateMapAndPaths()
{
    if (map_valid_)
        return;

    auto map = GetMapLayout();
    path_gen_.Generate(map.nodes);
    map_chunkizer_.Chunkize(*mg_res_, map, path_gen_.GetPathSet());

    map_valid_ = true;
}
