#include "resources.hpp"

#include <set>

#include "assets/asset_manager.hpp"

namespace
{

using namespace mg;

TemplateMaterialRef GetMaterialRef(const ResourceSet& res, const std::string& name)
{
    TemplateMaterialRef ref{};
    if (name == "terrain")
    {
        ref.type = TPL_MATERIAL_TERRAIN;
    }
    else if (name.starts_with("A_"))
    {
        ref.type = TPL_MATERIAL_AREA;
        ref.id = res.GetAreaTypes().GetIndexByName(name.substr(2));
    }
    else
    {
        ref.type = TPL_MATERIAL_NORMAL;
        ref.id = res.GetMaterials().GetIndexByName(name);
    }
    return ref;
}

TemplateMaterial LoadMaterial(CmdLineStream& iss)
{
    TemplateMaterial material{};
    std::string col_mat_str;
    iss >> col_mat_str;
    material.col_material = collision::GetMaterialByName(col_mat_str);

    material.material = assets::ParseMaterial(iss);
    material.name = material.material.name;

    return material;
}

TemplateProfile LoadTemplateProfile(const ResourceSet& res, CmdLineStream& iss)
{
    TemplateProfile profile;
    iss >> profile.name;

    auto model = assets::AssetManager::GetInstance().Get<assets::Model>("tpl_" + profile.name);

    const auto& surfaces = model->GetSurfaces();
    const auto& verts = model->GetVertices();
    const auto& tris = model->GetTriangles();

    struct Quad
    {
        std::array<uint32_t, 4> v{}; // 0: bot-left, 1: bot-right, 2: top-left, 3: top-right
        TemplateMaterialRef material{};
    };

    std::vector<Quad> quads;

    // A diagonal edge spans across both X and Y
    auto is_diagonal_edge = [&](uint32_t u, uint32_t v) {
        const auto& p1 = verts.positions[u];
        const auto& p2 = verts.positions[v];
        return std::abs(p1.x - p2.x) > 0.001f && std::abs(p1.y - p2.y) > 0.001f;
    };

    using Edge = std::pair<uint32_t, uint32_t>;
    auto make_edge = [](uint32_t u, uint32_t v) { return std::make_pair(std::min(u, v), std::max(u, v)); };

    for (const auto& surface : surfaces)
    {
        auto material = GetMaterialRef(res, surface.material.name);

        // Maps diagonal edge -> 3 vertices of the first half-quad triangle
        std::map<Edge, std::array<uint32_t, 3>> diag_map;

        for (uint32_t i = 0; i < surface.tri_count; ++i)
        {
            const auto& tri = tris[surface.tri_offset + i];
            const auto& tv = tri.vertices;

            Edge diag_edge{0, 0};
            bool found_diag = false;

            for (int j = 0; j < 3; ++j)
            {
                uint32_t u = tv[j];
                uint32_t v = tv[(j + 1) % 3];
                if (is_diagonal_edge(u, v))
                {
                    diag_edge = make_edge(u, v);
                    found_diag = true;
                    break;
                }
            }

            if (!found_diag)
            {
                throw std::runtime_error("Invalid profile mesh: triangle has no diagonal edge");
            }

            auto it = diag_map.find(diag_edge);
            if (it != diag_map.end())
            {
                // Find the non-shared vertex in the second triangle
                uint32_t extra_v = (tv[0] != diag_edge.first && tv[0] != diag_edge.second)   ? tv[0]
                                   : (tv[1] != diag_edge.first && tv[1] != diag_edge.second) ? tv[1]
                                                                                             : tv[2];

                std::array<uint32_t, 4> quad_verts = {it->second[0], it->second[1], it->second[2], extra_v};

                // Sort all 4 vertices spatially by Y, then X
                std::sort(quad_verts.begin(), quad_verts.end(), [&](uint32_t a, uint32_t b) {
                    const auto& posA = verts.positions[a];
                    const auto& posB = verts.positions[b];
                    if (std::abs(posA.y - posB.y) > 0.001f)
                    {
                        return posA.y < posB.y;
                    }
                    return posA.x < posB.x;
                });

                Quad quad;
                quad.v = quad_verts;
                quad.material = material;
                quads.push_back(quad);

                diag_map.erase(it);
            }
            else
            {
                diag_map[diag_edge] = {tv[0], tv[1], tv[2]};
            }
        }

        if (!diag_map.empty())
        {
            throw std::runtime_error("Invalid profile mesh: unmatched triangles remaining");
        }
    }

    // Convert quads to profile edges
    std::map<uint32_t, uint32_t> vert_map;
    for (const auto& quad : quads)
    {
        auto& edge = profile.edges.emplace_back();
        edge.material = quad.material;

        // Add bottom-edge vertices (0 and 1) to profile
        for (uint32_t i = 0; i < 2; ++i)
        {
            auto model_vert_idx = quad.v[i];
            auto model_vert_idx_next = quad.v[i + 2];

            auto it = vert_map.find(model_vert_idx);
            if (it != vert_map.end())
            {
                edge.verts[i] = it->second;
                continue;
            }

            TemplateProfileVertex profile_vert{};
            // pos
            profile_vert.pos = verts.positions[model_vert_idx];
            profile_vert.pos.y = 0.0f;

            // normal
            profile_vert.normal = verts.normals[model_vert_idx];

            // uv and calc advance
            profile_vert.uv = verts.uvs[model_vert_idx];
            auto pos_diff_y = verts.positions[model_vert_idx_next].y - verts.positions[model_vert_idx].y;
            auto uv_diff = verts.uvs[model_vert_idx_next] - profile_vert.uv;
            profile_vert.uv_advance = glm::abs(pos_diff_y) > 0.001f ? uv_diff / pos_diff_y : glm::vec2(0.0f, 0.0f);

            // add to profile and map
            edge.verts[i] = static_cast<uint32_t>(profile.verts.size());
            profile.verts.push_back(profile_vert);
            vert_map[model_vert_idx] = edge.verts[i];
        }

        float dy = verts.positions[quad.v[2]].y - verts.positions[quad.v[0]].y;
        float duv = verts.uvs[quad.v[2]].y - verts.uvs[quad.v[0]].y;
    }

    // find reversed edges
    for (const auto& edge : profile.edges)
    {
        std::array<glm::vec3, 2> search_pos;
        for (int i = 0; i < 2; ++i)
        {
            search_pos[i] = profile.verts[edge.verts[i]].pos;
            search_pos[i].x = -search_pos[i].x; // x mirror
        }

        bool found = false;

        for (const auto& other_edge : profile.edges)
        {
            if (edge.material != other_edge.material)
                continue;

            if ((glm::length(search_pos[0] - profile.verts[other_edge.verts[1]].pos) < 0.001f) &&
                (glm::length(search_pos[1] - profile.verts[other_edge.verts[0]].pos) < 0.001f))
            {
                TemplateProfileEdge reversed_edge{};
                reversed_edge.verts[0] = other_edge.verts[1];
                reversed_edge.verts[1] = other_edge.verts[0];
                reversed_edge.material = other_edge.material;
                profile.edges_reverse.push_back(reversed_edge);

                found = true;
                break;
            }
        }

        if (!found)
        {
            throw std::runtime_error("Invalid profile mesh: no matching reversed edge found (profile asymmetric)");
        }
    }

    // find graph lanes
    auto graph = model->GetGraph("roads"); // TODO: allow multiple graphs
    if (graph)
    {
        for (const auto& start_node : graph->nodes)
        {
            if (start_node.edges_count != 1)
                continue;

            const auto& end_node = graph->nodes[start_node.edges_start];

            auto& lane = profile.graph_lanes.emplace_back();
            lane.pos = start_node.position;
            lane.pos.y = 0.0f;
            lane.backward = start_node.position.y > end_node.position.y;
        }

        // find opposite lanes
        for (uint32_t i = 0; i < profile.graph_lanes.size(); ++i)
        {
            auto& lane = profile.graph_lanes[i];
            auto opposite_pos = glm::dvec3(-lane.pos.x, lane.pos.y, lane.pos.z); // mirror x
            lane.opposite_idx = INVALID_ID;
            for (uint32_t j = 0; j < profile.graph_lanes.size(); ++j)
            {
                if (i == j)
                    continue;
                auto& other_lane = profile.graph_lanes[j];
                if (glm::length(opposite_pos - other_lane.pos) < 0.01f && lane.backward != other_lane.backward)
                {
                    lane.opposite_idx = j;
                    break;
                }
            }
        }
    }
    
    return profile;
}

void NormalizeWeights(std::span<float> link_weights)
{
    float sum = 0.0f;
    for (float w : link_weights)
        sum += w;
    if (sum > 0.0f)
    {
        for (float& w : link_weights)
            w /= sum;
    }
}

uint32_t FindClosestLink(const glm::vec3& pos, const std::vector<TemplateMeshLink>& links)
{
    uint32_t closest_link = INVALID_ID;
    float closest_dist2 = std::numeric_limits<float>::max();
    for (uint32_t i = 0; i < links.size(); ++i)
    {
        const auto& link = links[i];
        auto d = pos - link.pos;
        float dist2 = glm::dot(d, d);
        if (dist2 < closest_dist2)
        {
            closest_dist2 = dist2;
            closest_link = i;
        }
    }
    return closest_link;
}

TemplateMesh LoadTemplateMesh(const ResourceSet& res, CmdLineStream& iss)
{
    TemplateMesh mesh{};
    iss >> mesh.name;

    auto model = assets::AssetManager::GetInstance().Get<assets::Model>("tpl_" + mesh.name);

    const auto& surfaces = model->GetSurfaces();
    const auto& verts = model->GetVertices();
    const auto& tris = model->GetTriangles();

    // copy vertices
    for (uint32_t i = 0; i < verts.positions.size(); ++i)
    {
        TemplateMeshVertex tpl_vert{};
        tpl_vert.pos = verts.positions[i];
        tpl_vert.normal = verts.normals[i];
        tpl_vert.uv = verts.uvs[i];
        tpl_vert.link_weights = {0.0f, 0.0f, 0.0f, 0.0f};
        mesh.verts.push_back(tpl_vert);
    }

    struct Edge
    {
        std::array<uint32_t, 2> verts;
        TemplateMaterialRef material;

        Edge(uint32_t v0, uint32_t v1, const TemplateMaterialRef& mat) : verts{v0, v1}, material(mat)
        {
            if (verts[0] > verts[1])
            {
                std::swap(verts[0], verts[1]);
            }
        }

        bool operator<(const Edge& other) const
        {
            return std::tie(verts[0], verts[1], material.type, material.id) <
                   std::tie(other.verts[0], other.verts[1], other.material.type, other.material.id);
        }
    };

    std::set<Edge> edges;

    // copy triangles
    for (const auto& surface : surfaces)
    {
        auto material = GetMaterialRef(res, surface.material.name);
        for (uint32_t i = 0; i < surface.tri_count; ++i)
        {
            const auto& tri = tris[surface.tri_offset + i];
            const auto& tv = tri.vertices;
            TemplateMeshTriangle tpl_tri{};
            tpl_tri.material = material;
            tpl_tri.tri[0] = tv[0];
            tpl_tri.tri[1] = tv[1];
            tpl_tri.tri[2] = tv[2];
            mesh.tris.push_back(tpl_tri);

            // add edges
            edges.insert(Edge(tv[0], tv[1], material));
            edges.insert(Edge(tv[1], tv[2], material));
            edges.insert(Edge(tv[2], tv[0], material));
        }
    }

    // copy graph
    auto graph = model->GetGraph("roads"); // TODO: allow multiple graphs
    if (graph)
    {
        mesh.graph_nodes.resize(graph->nodes.size());
        for (uint32_t i = 0; i < graph->nodes.size(); ++i)
        {
            mesh.graph_nodes[i].node = graph->nodes[i];
        }

        mesh.graph_edges = graph->edges;
    }

    // process links
    std::string loc_name = "link0";
    for (uint32_t i = 0; i < 4; ++i)
    {
        loc_name[4] = '0' + i;
        auto loc = model->GetLocation(loc_name);
        if (!loc)
            break;

        TemplateMeshLink link{};

        // TODO: get profile from model param
        link.profile_id = res.GetProfiles().GetIndexByName("road1");
        auto& profile = res.GetProfiles().GetByIndex(link.profile_id);

        link.pos = loc->position;

        auto loc_matrix = loc->ToMatrix();
        auto inv_loc_matrix = glm::inverse(loc_matrix);
        link.margin = -inv_loc_matrix[3].y;
        link.start_matrix = inv_loc_matrix;
        link.start_matrix[3].y = 0.0f;
        link.end_matrix =
            glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 0.0f, 1.0f)) * link.start_matrix;

        link.profile_vert_mappings.resize(profile.verts.size(), UINT32_MAX);

        // find matching edges in mesh
        for (uint32_t j = 0; j < profile.edges.size(); ++j)
        {
            const auto& edge = profile.edges[j];

            auto [i0, i1] = edge.verts;
            auto& p0 = profile.verts[i0].pos;
            auto& p1 = profile.verts[i1].pos;

            bool found = false;

            for (const auto& mesh_edge : edges)
            {
                if (mesh_edge.material != edge.material)
                    continue;

                auto& m0 = mesh.verts[mesh_edge.verts[0]].pos;
                auto& m1 = mesh.verts[mesh_edge.verts[1]].pos;

                glm::vec3 l0 = inv_loc_matrix * glm::vec4(m0, 1.0f);
                glm::vec3 l1 = inv_loc_matrix * glm::vec4(m1, 1.0f);

                constexpr float max_dist = 0.01f;
                constexpr float max_dist2 = max_dist * max_dist;

                // Test direct alignment
                auto d00 = p0 - l0;
                auto d11 = p1 - l1;
                bool match_direct = (glm::dot(d00, d00) <= max_dist2 && glm::dot(d11, d11) <= max_dist2);

                // Test swapped alignment
                auto d01 = p0 - l1;
                auto d10 = p1 - l0;
                bool match_swapped = (glm::dot(d01, d01) <= max_dist2 && glm::dot(d10, d10) <= max_dist2);

                if (!match_direct && !match_swapped)
                {
                    // does not match either orientation
                    continue;
                }

                bool swapped = match_swapped && !match_direct;

                auto mapped_verts = mesh_edge.verts;
                if (swapped)
                {
                    std::swap(mapped_verts[0], mapped_verts[1]);
                }

                link.profile_vert_mappings[i0] = mapped_verts[0];
                link.profile_vert_mappings[i1] = mapped_verts[1];

                found = true;
                break;
            }

            if (!found)
            {
                // no matching edge found
                throw std::runtime_error("No matching edge found");
            }

        }

        // find matching graph nodes for profile lanes
        for (uint32_t j = 0; j < profile.graph_lanes.size(); ++j)
        {
            auto& lane = profile.graph_lanes[j];
            glm::dvec3 lane_pos = loc_matrix * glm::vec4(lane.pos, 1.0f);

            bool found = false;

            for (uint32_t m = 0; m < mesh.graph_nodes.size(); ++m)
            {
                auto& mesh_node = mesh.graph_nodes[m];
                if (glm::length(lane_pos - mesh_node.node.position) < 0.01f)
                {
                    link.profile_node_mappings.push_back(m);
                    found = true;
                    break;
                }
            }

            if (!found)
            {
                throw std::runtime_error("No matching graph node found for profile lane");
            }
        }

        mesh.links.emplace_back(std::move(link));
    }

    // calc vertex weights for links
    std::vector<std::optional<uint32_t>> weight_groups(mesh.links.size());

    std::string wg_name = "link0";
    bool has_weight_groups = false;
    for (uint32_t i = 0; i < mesh.links.size(); ++i)
    {
        wg_name[4] = '0' + i;
        auto wg_idx = model->GetWeightGroupIndex(wg_name);
        if (wg_idx)
        {
            weight_groups[i] = *wg_idx;
            has_weight_groups = true;
        }
    }

    // init weights to a small value to avoid zero weights
    for (auto& v : mesh.verts)
    {
        v.link_weights.fill(0.0001f);
    }

    if (has_weight_groups)
    {
        // weight groups defined, use them
        for (uint32_t i = 0; i < mesh.verts.size(); ++i)
        {
            auto& v = mesh.verts[i];
            auto weights = model->GetVertexWeights(i);

            for (uint32_t i = 0; i < mesh.links.size(); ++i)
            {
                auto wg_idx = weight_groups[i];
                if (!wg_idx)
                    continue;

                float weight = weights[*wg_idx];
                v.link_weights[i] = weight;
            }

            NormalizeWeights(v.link_weights);
        }
    }
    else if (!mesh.links.empty())
    {
        // no weight groups defined, use distance-based weights
        for (auto& v : mesh.verts)
        {
            uint32_t closest_link = FindClosestLink(v.pos, mesh.links);
            v.link_weights[closest_link] = 1.0f;
            NormalizeWeights(v.link_weights);
        }
    }

    // set weights for nodes
    for (auto& node : mesh.graph_nodes)
    {
        node.link_weights.fill(0.0001f);
        auto closest_link = FindClosestLink(node.node.position, mesh.links);
        node.link_weights[closest_link] = 1.0f;
        NormalizeWeights(node.link_weights);
    }

    return mesh;
}

StaticObjectModel LoadStaticObjectModel(const ResourceSet& res, CmdLineStream& iss)
{
    StaticObjectModel obj_model{};
    iss >> obj_model.name >> obj_model.path;

    auto model = assets::AssetManager::GetInstance().Get<assets::Model>(obj_model.name);
    if (!model)
    {
        throw std::runtime_error("Failed to load model: " + obj_model.name);
    }

    obj_model.model = model;

    std::string param;
    while (!iss.Eol())
    {
        iss >> param;

        if (param == "+basemesh")
        {
            std::string base_mesh_name;
            iss >> base_mesh_name;
            obj_model.base_mesh_id = res.GetMeshes().GetIndexByName(base_mesh_name);
        }
        else if (param == "+lodmesh")
        {
            std::string cross_mesh_name;
            iss >> cross_mesh_name;
            obj_model.cross_mesh_id = res.GetMeshes().GetIndexByName(cross_mesh_name);
        }

    }

    return obj_model;
}

GroundType ParseGroundType(const std::string& str)
{
    if (str == "grass")
        return GROUND_GRASS;
    else if (str == "forest")
        return GROUND_FOREST;
    else if (str == "field")
        return GROUND_FIELD;
    else if (str == "sand")
        return GROUND_SAND;
    else
        throw std::runtime_error("Unknown ground type: " + str);
}

VegetationType ParseVegetationType(const std::string& str)
{
    if (str == "none")
        return VEGETATION_NONE;
    else if (str == "grass")
        return VEGETATION_GRASS;
    else if (str == "forest")
        return VEGETATION_FOREST;
    else if (str == "field_wheat")
        return VEGETATION_FIELD_WHEAT;
    else
        throw std::runtime_error("Unknown vegetation type: " + str);
}

AreaType LoadAreaType(const ResourceSet& res, CmdLineStream& iss)
{
    AreaType area_type{};
    iss >> area_type.name;

    while (!iss.Eol())
    {
        std::string param;
        iss >> param;
        if (param == "+height")
        {
            area_type.params.flags |= AF_HEIGHT;
        }
        else if (param == "+cut")
        {
            area_type.params.flags |= AF_CUT;
        }
        else if (param == "+deforest")
        {
            area_type.params.flags |= AF_DEFOREST;
        }
        else if (param == "+obstruct")
        {
            area_type.params.flags |= AF_OBSTRUCT;
        }
        else if (param == "+ground")
        {
            std::string ground_type_str;
            iss >> ground_type_str;
            area_type.params.ground_type = ParseGroundType(ground_type_str);
        }
        else if (param == "+veg")
        {
            std::string vegetation_type_str;
            iss >> vegetation_type_str;
            area_type.params.vegetation_type = ParseVegetationType(vegetation_type_str);
        }
    }

    return area_type;
}

LocationType LoadLocationType(const ResourceSet& res, CmdLineStream& iss)
{
    LocationType loc_type{};
    iss >> loc_type.name >> loc_type.display_type >> loc_type.display_name;
    return loc_type;
}

} // namespace

std::shared_ptr<mg::ResourceSet> mg::ResourceSet::Load(const std::string& path)
{
    return LoadFromFile("data/" + path + ".mg");
}

std::shared_ptr<mg::ResourceSet> mg::ResourceSet::LoadFromFile(const std::string& path)
{
    auto res = std::make_shared<ResourceSet>();

    assets::LoadCMDFile(path, [&](const std::string& command, CmdLineStream& iss) {
        if (command == "mat")
        {
            auto material = LoadMaterial(iss);
            auto name = material.name;
            res->materials_.Add(name, std::move(material));
        }
        else if (command == "tpl_profile")
        {
            auto profile = LoadTemplateProfile(*res, iss);
            auto name = profile.name;
            res->profiles_.Add(name, std::move(profile));
        }
        else if (command == "tpl_mesh")
        {
            auto mesh = LoadTemplateMesh(*res, iss);
            auto name = mesh.name;
            res->meshes_.Add(name, std::move(mesh));
        }
        else if (command == "model")
        {
            auto obj_model = LoadStaticObjectModel(*res, iss);
            auto name = obj_model.name;
            auto path = obj_model.path;
            auto id = res->models_.Add(name, std::move(obj_model));
            res->AddStaticModelDirEntry(path, id);
        }
        else if (command == "areatype")
        {
            auto area_type = LoadAreaType(*res, iss);
            auto name = area_type.name;
            res->area_types_.Add(name, std::move(area_type));
        }
        else if (command == "loc")
        {
            auto loc_type = LoadLocationType(*res, iss);
            auto name = loc_type.name;
            res->loc_types_.Add(name, std::move(loc_type));
        }
        else
        {
            throw std::runtime_error("Unknown command in resource file: " + command);
        }
    });

    return res;
}

void mg::ResourceSet::AddStaticModelDirEntry(const std::string& path, uint32_t id)
{
    StaticObjectModelDir* current_dir = &models_root_;

    std::string_view remaining_path = path;

    while (true)
    {
        auto pos = remaining_path.find('/');
        if (pos == std::string_view::npos)
        {
            std::string_view model_name = remaining_path;
            current_dir->models[std::string(model_name)] = id;
            break;
        }

        std::string_view dir_name = remaining_path.substr(0, pos);
        remaining_path.remove_prefix(pos + 1);
        current_dir = &current_dir->subdirs[std::string(dir_name)];
    }
}
