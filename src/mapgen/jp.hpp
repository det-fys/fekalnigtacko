#pragma once

#include <array>

#include "path_gen.hpp"
#include "utils/spline.hpp"

// Junction & paths utils

namespace mg
{

class JPGenerator
{
public:
    void InitJunction(const ResourceSet& res, const PathSet& jp, const Junction& junction);
    void InitPath(const ResourceSet& res, const PathSet& jp, uint32_t path_id);
    double GetPathLength() const;

    glm::dvec3 DeformJunctionVertex(const mg::TemplateMesh& mesh, const Junction& junction, const glm::vec3& pos,
                                    std::span<const float> link_weights) const;

    glm::dvec3 DeformPathVertex(const glm::vec3& pos, double t) const;

private:
    std::array<SplinePath, 4> path_splines;
};

} // namespace mg