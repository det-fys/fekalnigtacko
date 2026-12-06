#pragma once

#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace assets
{

struct GraphNode
{
    glm::dvec3 position{0.0};
    uint32_t edges_start = 0;
    uint32_t edges_count = 0;
};

struct GraphEdge
{
    uint32_t node_idx = 0;
    // float cost = 0.0f;
};

struct Graph
{
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
};

} // namespace assets
