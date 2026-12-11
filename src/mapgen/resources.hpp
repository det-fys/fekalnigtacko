#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "assets/asset_manager.hpp"
#include "assets/material.hpp"
#include "assets/model.hpp"
#include "defs.hpp"

namespace mg
{

static constexpr uint32_t INVALID_RES_ID = 0xFFFFFFFF;

// material

enum TemplateMaterialType : uint8_t
{
    TPL_MATERIAL_NORMAL,  // custom material
    TPL_MATERIAL_TERRAIN, // uses local terrain material & color
    TPL_MATERIAL_AREA,    // generates area mesh
};

struct TemplateMaterialRef
{
    TemplateMaterialType type = TPL_MATERIAL_NORMAL;
    
    // TPL_MATERIAL_NORMAL: material id
    // TPL_MATERIAL_TERRAIN: ignored
    // TPL_MATERIAL_AREA: area type id
    uint16_t id = 0; 

    bool operator==(const TemplateMaterialRef& other) const { return type == other.type && id == other.id; }
};

struct TemplateMaterial
{
    std::string name;
    assets::ModelMaterial material;
    collision::Material col_material = collision::PM_NONE;
};

// profile

struct TemplateProfileVertex
{
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec2 uv_advance;
};

struct TemplateProfileEdge
{
    std::array<uint32_t, 2> verts;
    TemplateMaterialRef material;
};

struct TemplateProfileGraphLane
{
    glm::dvec3 pos{0.0f};
    bool backward = false;
    uint32_t opposite_idx = INVALID_ID; // index of the lane in the opposite direction
};

struct TemplateProfile
{
    std::string name;
    std::vector<TemplateProfileVertex> verts;
    std::vector<TemplateProfileEdge> edges;
    std::vector<TemplateProfileEdge> edges_reverse;
    std::vector<TemplateProfileGraphLane> graph_lanes;
};

// mesh

struct TemplateMeshVertex
{
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    std::array<float, 4> link_weights;
    //bool is_link_vertex = false;
};

struct TemplateMeshTriangle
{
    Triangle tri;
    TemplateMaterialRef material;
};

//struct TemplateMeshLinkEdgeMapping
//{
//    std::array<uint32_t, 2> mesh_verts{};
//};

struct TemplateMeshLink
{
    uint32_t profile_id = INVALID_RES_ID;
    glm::vec3 pos{0.0f};
    //std::vector<TemplateMeshLinkEdgeMapping> edge_mappings;
    std::vector<uint32_t> profile_vert_mappings; // profile vertex index -> mesh vertex index
    std::vector<uint32_t> profile_node_mappings; // profile graph lane index -> mesh node index
    float margin = 0.0f;
    glm::mat4 start_matrix{1.0f};
    glm::mat4 end_matrix{1.0f};
};

struct TemplateMeshGraphNode
{
    assets::GraphNode node;
    std::array<float, 4> link_weights;
};

struct TemplateMesh
{
    std::string name;
    
    std::vector<TemplateMeshVertex> verts;
    std::vector<TemplateMeshTriangle> tris;

    std::vector<TemplateMeshLink> links;

    std::vector<TemplateMeshGraphNode> graph_nodes;
    std::vector<assets::GraphEdge> graph_edges; // indices into graph_nodes

};

// model

struct StaticObjectModel
{
    std::string name;
    std::string path;
    std::shared_ptr<const assets::Model> model;
    uint32_t base_mesh_id = INVALID_RES_ID;
    uint32_t cross_mesh_id = INVALID_RES_ID;
};

// model directory
struct StaticObjectModelDir
{
    std::map<std::string, StaticObjectModelDir> subdirs;
    std::map<std::string, uint32_t> models;
};

// area type

enum GroundType : uint8_t
{
    GROUND_GRASS,
    GROUND_FOREST,
    GROUND_FIELD,
    GROUND_SAND,
};

enum VegetationType : uint8_t
{
    VEGETATION_NONE,
    VEGETATION_GRASS,
    VEGETATION_FOREST,
    VEGETATION_FIELD_WHEAT,  
};

using AreaFlags = uint8_t;
enum AreaFlag : AreaFlags
{
    AF_NONE = 0,
    AF_HEIGHT = 1,
    AF_CUT = 2,
    AF_DEFOREST = 4,
    AF_OBSTRUCT = 8,
};

struct AreaParams
{
    GroundType ground_type = GROUND_GRASS;
    VegetationType vegetation_type = VEGETATION_GRASS;
    AreaFlags flags = AF_NONE;
};

struct AreaType
{
    std::string name;
    //TemplateMaterialRef ground_material{};
        
    AreaParams params{};
};

// locations
struct LocationType
{
    std::string name;
    std::string display_type;
    std::string display_name;
};

// set

template <typename T>
class ResourceArray
{
public:
    ResourceArray() = default;

    uint32_t Add(const std::string& name, T&& item)
    {
        uint32_t idx = static_cast<uint32_t>(resources_.size());
        resources_.emplace_back(std::move(item));
        name_map_[name] = idx;
        return idx;
    }

    uint32_t GetIndexByName(const std::string& name) const
    {
        auto it = name_map_.find(name);
        return it != name_map_.end() ? it->second : INVALID_RES_ID;
    }

    const T* TryGetByIndex(uint32_t idx) const { return idx < resources_.size() ? &resources_[idx] : nullptr; }
    const T* TryGetByName(const std::string& name) const { return TryGetByIndex(GetIndexByName(name)); }

    const T& GetByIndex(uint32_t idx) const
    {
        if (idx >= resources_.size())
            throw std::out_of_range("Index out of range");
        return resources_[idx];
    }

    const T& GetByName(const std::string& name) const
    {
        uint32_t idx = GetIndexByName(name);
        if (idx == INVALID_RES_ID)
            throw std::out_of_range("Name not found");
        return GetByIndex(idx);
    }

    const uint32_t Size() const { return static_cast<uint32_t>(resources_.size()); }

private:
    std::vector<T> resources_;
    std::map<std::string, uint32_t> name_map_;
};

struct ResourceSet : public assets::Asset
{
public:
    ResourceSet() = default;

    static std::shared_ptr<ResourceSet> Load(const std::string& path);
    static std::shared_ptr<ResourceSet> LoadFromFile(const std::string& path);

    const ResourceArray<TemplateMaterial>& GetMaterials() const { return materials_; }
    const ResourceArray<TemplateProfile>& GetProfiles() const { return profiles_; }
    const ResourceArray<TemplateMesh>& GetMeshes() const { return meshes_; }
    const ResourceArray<StaticObjectModel>& GetModels() const { return models_; }
    const ResourceArray<AreaType>& GetAreaTypes() const { return area_types_; }
    const ResourceArray<LocationType>& GetLocationTypes() const { return loc_types_; }

    const StaticObjectModelDir& GetStaticModelsRoot() const { return models_root_; }

private:
    void AddStaticModelDirEntry(const std::string& path, uint32_t id);

private:
    ResourceArray<TemplateMaterial> materials_;
    ResourceArray<TemplateProfile> profiles_;
    ResourceArray<TemplateMesh> meshes_;
    ResourceArray<StaticObjectModel> models_;
    ResourceArray<AreaType> area_types_;
    ResourceArray<LocationType> loc_types_;

    StaticObjectModelDir models_root_;
};

} // namespace mg
