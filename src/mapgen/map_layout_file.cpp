#include "map_layout_file.hpp"

namespace
{

void WriteFarTransform(std::ostream& os, const FarMatrix& trans)
{
    os << trans.position.x << ' ' << trans.position.y << ' ' << trans.position.z << ' ';
    for (int i = 0; i < 3; ++i)
        os << trans.basis[i][0] << ' ' << trans.basis[i][1] << ' ' << trans.basis[i][2] << ' ';
}

FarMatrix ReadFarTransform(CmdLineStream& is)
{
    FarMatrix trans{1.0f};
    is >> trans.position.x >> trans.position.y >> trans.position.z;
    for (int i = 0; i < 3; ++i)
        is >> trans.basis[i][0] >> trans.basis[i][1] >> trans.basis[i][2];
    return trans;
}

} // namespace

void mg::SaveMapLayout(const std::string& file_name, const ResourceSet& res, const MapLayout& map)
{
    std::ostringstream oss;

    // write objs
    for (const auto& obj : map.objs)
    {
        auto& mgmodel = res.GetModels().GetByIndex(obj.model_id);

        const auto& trans = obj.trans;
        oss << "obj " << mgmodel.name << ' ';
        WriteFarTransform(oss, trans);
        oss << '\n';
    }

    // write waypoints
    for (const auto& [id, node] : map.nodes)
    {
        const auto& pos = node.pos;

        oss << "node " << id << ' ';

        oss << pos.x << ' ' << pos.y << ' ' << pos.z << ' ';

        // links
        for (auto link_id : node.links)
        {
            oss << ' ' << link_id;
        }
        oss << ' ';

        // mesh
        if (node.mesh_id != mg::INVALID_RES_ID)
        {
            oss << " +mesh " << res.GetMeshes().GetByIndex(node.mesh_id).name;
        }

        oss << '\n';
    }

    // write areas
    for (const auto& area : map.areas)
    {
        oss << "area ";
        oss << (area.area_type_id == mg::INVALID_RES_ID ? "none" : res.GetAreaTypes().GetByIndex(area.area_type_id).name);
        
        oss << ' ' << area.verts.size() << ' ';
        for (const auto& vert : area.verts)
        {
            oss << ' ' << vert.x << ' ' << vert.y << ' ' << vert.z << ' ';
        }
        oss << '\n';
    }

    // write locations
    for (const auto& loc : map.locations)
    {
        const auto& loc_type = res.GetLocationTypes().GetByIndex(loc.loc_id);

        oss << "loc " << loc_type.name << ' ';
        WriteFarTransform(oss, loc.trans);
        oss << '\n';
    }

    fs::WriteFile(file_name, oss.str());
}

mg::MapLayout mg::LoadMapLayout(const std::string& file_name, const ResourceSet& res)
{
    MapLayout map{};

    assets::LoadCMDFile(file_name, [&](const std::string& cmd, CmdLineStream& iss) {
        if (cmd == "obj")
        {
            std::string model_name;
            FarMatrix trans{1.0f};
            iss >> model_name;
            trans = ReadFarTransform(iss);

            auto model_id = res.GetModels().GetIndexByName(model_name);
            if (model_id == INVALID_RES_ID)
                throw std::runtime_error("Unknown model: " + model_name);

            auto& obj = map.objs.emplace_back();
            obj.trans = trans;
            obj.model_id = model_id;
        }
        else if (cmd == "node")
        {
            uint32_t id;
            iss >> id;

            auto& node = map.nodes[id];

            iss >> node.pos.x >> node.pos.y >> node.pos.z;

            // read links
            for (int i = 0; i < 4; ++i)
            {
                iss >> node.links[i];
            }

            while (!iss.Eol())
            {
                std::string param;
                iss >> param;

                if (param == "+mesh")
                {
                    std::string mesh_name;
                    iss >> mesh_name;
                    node.mesh_id = res.GetMeshes().GetIndexByName(mesh_name);
                }
                else
                {
                    throw std::runtime_error("Unknown waypoint parameter: " + param);
                }
            }
        }
        else if (cmd == "area")
        {
            std::string area_type_name;
            uint32_t num_verts;
            iss >> area_type_name >> num_verts;

            auto area_type_id =
                area_type_name == "none" ? INVALID_RES_ID : res.GetAreaTypes().GetIndexByName(area_type_name);

            auto& area = map.areas.emplace_back();
            area.area_type_id = area_type_id;
            
            for (uint32_t i = 0; i < num_verts; ++i)
            {
                glm::dvec3 vert{};
                iss >> vert.x >> vert.y >> vert.z;
                area.verts.push_back(vert);
            }
        }
        else if (cmd == "loc")
        {
            std::string loc_type_name;
            iss >> loc_type_name;

            auto loc_type_id = res.GetLocationTypes().GetIndexByName(loc_type_name);
            if (loc_type_id == INVALID_RES_ID)
                throw std::runtime_error("Unknown location type: " + loc_type_name);
            
            auto& loc = map.locations.emplace_back();
            loc.loc_id = loc_type_id;
            loc.trans = ReadFarTransform(iss);
        }
        else
        {
            throw std::runtime_error("Unknown command: " + cmd);
        }
    });

    return map;
}
