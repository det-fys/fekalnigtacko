#include "graph_gen.hpp"

mg::GraphGenerator::GraphGenerator(const ResourceSet& res) : res_(res) {}

void mg::GraphGenerator::Generate(assets::Graph& graph, const PathSet& jp)
{
    nodes_.clear();
    edges_.clear();

    // gen junctions
    junctions_gen_.resize(jp.junctions.size());
    for (uint32_t i = 0; i < jp.junctions.size(); ++i)
    {
        GenerateJunctionNodes(jp, jp.junctions[i], junctions_gen_[i]);
    }

    // gen paths
    for (uint32_t i = 0; i < jp.paths.size(); ++i)
    {
        GeneratePathNodes(jp, i);
    }

    graph.nodes = std::move(nodes_);
    ResolveEdges(graph);
}

void mg::GraphGenerator::GenerateJunctionNodes(const PathSet& jp, const Junction& junction,
                                               JunctionGraphGenInfo& junction_gen)
{
    junction_gen.base_node = static_cast<uint32_t>(nodes_.size());

    jp_gen_.InitJunction(res_, jp, junction);

    const auto& mesh = res_.GetMeshes().GetByIndex(junction.mesh_id);

    for (uint32_t i = 0; i < mesh.graph_nodes.size(); ++i)
    {
        const auto& mesh_node = mesh.graph_nodes[i];
        auto far_pos = jp_gen_.DeformJunctionVertex(mesh, junction, mesh_node.node.position, mesh_node.link_weights);
        assets::GraphNode graph_node{};
        graph_node.position = far_pos;
        nodes_.push_back(graph_node);

        // add internal edges
        for (uint32_t j = 0; j < mesh_node.node.edges_count; ++j)
        {
            AddEdge(junction_gen.base_node + i,
                    junction_gen.base_node + mesh.graph_edges[mesh_node.node.edges_start + j].node_idx);
        }
    }
}

void mg::GraphGenerator::GeneratePathNodes(const PathSet& jp, uint32_t path_id)
{
    const auto& path = jp.paths[path_id];

    const auto& start_endpoint = path.endpoints[0];
    const auto& end_endpoint = path.endpoints[1];

    const auto& start_junction = jp.junctions[start_endpoint.junction_id];
    const auto& start_junction_gen = junctions_gen_[start_endpoint.junction_id];
    const auto& start_junction_mesh = res_.GetMeshes().GetByIndex(start_junction.mesh_id);
    const auto& end_junction = jp.junctions[end_endpoint.junction_id];
    const auto& end_junction_gen = junctions_gen_[end_endpoint.junction_id];
    const auto& end_junction_mesh = res_.GetMeshes().GetByIndex(end_junction.mesh_id);

    const auto& profile = res_.GetProfiles().GetByIndex(start_junction_mesh.links[start_endpoint.link_idx].profile_id);

    const auto node_count = static_cast<uint32_t>(profile.verts.size());
    std::vector<uint32_t> nodes(node_count * 2);
    std::span<uint32_t> start_nodes(nodes.data(), node_count);
    std::span<uint32_t> end_nodes(nodes.data() + node_count, node_count);

    jp_gen_.InitPath(res_, jp, path_id);

    LoadJunctionLinkProfileNodes(start_junction, start_junction_gen, start_endpoint.link_idx, start_nodes);

    const auto step_size = 3.0;
    const auto min_step = step_size * 0.5;
    const auto start_margin = start_junction_mesh.links[start_endpoint.link_idx].margin;
    const auto start_t = start_margin + step_size;
    const auto end_margin = end_junction_mesh.links[end_endpoint.link_idx].margin;
    const auto end_with_margin = jp_gen_.GetPathLength() - end_margin;
    const auto end_t = end_with_margin - min_step;

    for (double t = start_t; t < end_t; t += step_size)
    {
        InsertPathProfileNodes(profile, t, end_nodes);
        ConnectPathSegment(profile, start_nodes, end_nodes, false);

        std::swap(start_nodes, end_nodes);
    }

    // final segment
    LoadJunctionLinkProfileNodes(end_junction, end_junction_gen, end_endpoint.link_idx, end_nodes);
    ConnectPathSegment(profile, start_nodes, end_nodes, true);
}

void mg::GraphGenerator::LoadJunctionLinkProfileNodes(const Junction& junction,
                                                      const JunctionGraphGenInfo& junction_gen, uint32_t link_idx,
                                                      std::span<uint32_t> out_nodes) const
{
    const auto& mesh = res_.GetMeshes().GetByIndex(junction.mesh_id);
    const auto& mesh_link = mesh.links[link_idx];
    for (uint32_t i = 0; i < mesh_link.profile_node_mappings.size(); ++i)
    {
        const auto& profile_node = mesh_link.profile_node_mappings[i];
        out_nodes[i] = junction_gen.base_node + profile_node;
    }
}

void mg::GraphGenerator::InsertPathProfileNodes(const mg::TemplateProfile& profile, double t,
                                                std::span<uint32_t> out_nodes)
{
    auto base_node = static_cast<uint32_t>(nodes_.size());
    nodes_.resize(base_node + profile.graph_lanes.size());
    for (uint32_t i = 0; i < profile.graph_lanes.size(); ++i)
    {
        const auto& profile_node = profile.graph_lanes[i];
        auto& node = nodes_[base_node + i];

        auto far_pos = jp_gen_.DeformPathVertex(profile_node.pos, t);
        node.position = far_pos;

        out_nodes[i] = base_node + i;
    }
}

void mg::GraphGenerator::ConnectPathSegment(const mg::TemplateProfile& profile, std::span<uint32_t> start_nodes,
                                            std::span<uint32_t> end_nodes, bool is_final)
{
    for (uint32_t i = 0; i < profile.graph_lanes.size(); ++i)
    {
        const auto& lane = profile.graph_lanes[i];

        auto start_node = start_nodes[i];
        auto end_node = end_nodes[is_final ? lane.opposite_idx : i];

        if (lane.backward)
            std::swap(start_node, end_node);

        AddEdge(start_node, end_node);
    }
}

void mg::GraphGenerator::AddEdge(uint32_t from_node, uint32_t to_node)
{
    auto& edge = edges_[std::make_tuple(from_node, to_node)];
    edge.node_idx = to_node;
    // maybe add cost later
}

void mg::GraphGenerator::ResolveEdges(assets::Graph& graph) const
{
    graph.edges.clear();
    graph.edges.reserve(edges_.size());

    // sorted by start node so it will work
    for (const auto& [key, edge] : edges_)
    {
        const auto& [from_node, to_node] = key;
        auto& node = graph.nodes[from_node];

        if (node.edges_count == 0)
        {
            // first edge, mark start
            node.edges_start = static_cast<uint32_t>(graph.edges.size());
        }

        ++node.edges_count;

        graph.edges.push_back(edge);
    }
}

assets::Graph mg::GenerateGraph(const ResourceSet& res, const PathSet& jp)
{
    assets::Graph graph;
    GraphGenerator generator(res);
    generator.Generate(graph, jp);
    return graph;
}
