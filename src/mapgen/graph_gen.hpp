#pragma once

#include "assets/graph.hpp"
#include "jp.hpp"

namespace mg
{

struct JunctionGraphGenInfo
{
    uint32_t base_node = INVALID_ID;
};

class GraphGenerator
{
public:
    GraphGenerator(const ResourceSet& res);

    void Generate(assets::Graph& graph, const PathSet& jp);

private:
    void GenerateJunctionNodes(const PathSet& jp, const Junction& junction, JunctionGraphGenInfo& junction_gen);

    void GeneratePathNodes(const PathSet& jp, uint32_t path_id);
    void LoadJunctionLinkProfileNodes(const Junction& junction, const JunctionGraphGenInfo& junction_gen,
                                      uint32_t link_idx, std::span<uint32_t> out_nodes) const;
    void InsertPathProfileNodes(const mg::TemplateProfile& profile, double t, std::span<uint32_t> out_nodes);
    void ConnectPathSegment(const mg::TemplateProfile& profile, std::span<uint32_t> start_nodes,
                            std::span<uint32_t> end_nodes, bool is_final);

    void AddEdge(uint32_t from_node, uint32_t to_node);
    void ResolveEdges(assets::Graph& graph) const;

private:
    const ResourceSet& res_;

    std::vector<JunctionGraphGenInfo> junctions_gen_;
    JPGenerator jp_gen_;

    std::vector<assets::GraphNode> nodes_;
    std::map<std::tuple<uint32_t, uint32_t>, assets::GraphEdge> edges_; // (from, to) -> edge info
};

assets::Graph GenerateGraph(const ResourceSet& res, const PathSet& jp);

} // namespace mg