#include "jp.hpp"

void mg::JPGenerator::InitJunction(const ResourceSet& res, const PathSet& jp, const Junction& junction)
{
    const auto& mesh = res.GetMeshes().GetByIndex(junction.mesh_id);

    for (uint32_t i = 0; i < mesh.links.size(); ++i)
    {
        auto& junction_link = junction.links[i];
        if (junction_link.path_id == INVALID_ID)
            continue; // no path for this link
        const auto& path = jp.paths[junction_link.path_id];
        path_splines[i].SetPoints(jp.GetPathPoints(junction_link.path_id));
    }
}

void mg::JPGenerator::InitPath(const ResourceSet& res, const PathSet& jp, uint32_t path_id)
{
    path_splines[0].SetPoints(jp.GetPathPoints(path_id));
}

double mg::JPGenerator::GetPathLength() const
{
    return path_splines[0].GetTotalLength();
}

glm::dvec3 mg::JPGenerator::DeformJunctionVertex(const mg::TemplateMesh& mesh, const Junction& junction,
                                                 const glm::vec3& pos, std::span<const float> link_weights) const
{
    glm::dvec3 far_pos(0.0);
    double total_w = 0.0;

    for (uint32_t i = 0; i < mesh.links.size(); ++i)
    {
        auto& mesh_link = mesh.links[i];
        auto& junction_link = junction.links[i];

        if (junction_link.path_id == INVALID_ID)
            continue; // no path for this link

        glm::vec3 spline_pos;
        if (!junction_link.path_from_end)
        {
            spline_pos = mesh_link.start_matrix * glm::vec4(pos, 1.0f);
        }
        else
        {
            spline_pos = mesh_link.end_matrix * glm::vec4(pos, 1.0f);
            spline_pos.y += path_splines[i].GetTotalLength();
        }

        double w = link_weights[i];
        far_pos += path_splines[i].DeformVertex(spline_pos) * w;
        total_w += w;
    }

    if (total_w > 0.0)
    {
        far_pos /= total_w;
    }
    else
    {
        // default to junction position
        far_pos = glm::dvec3(pos) + junction.pos;
    }

    return far_pos;
}

glm::dvec3 mg::JPGenerator::DeformPathVertex(const glm::vec3& pos, double t) const
{
    return path_splines[0].DeformVertex(glm::dvec3(pos.x, t, pos.z));
}
