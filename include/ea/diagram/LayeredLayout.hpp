#pragma once

// Layered ("Sugiyama") layout with orthogonal connector routing. Pure, no Qt, no repository.
//
//   1. cycles are broken and every symbol gets a layer: parents (generalization / realization
//      suppliers, wholes of a composition, sources of a flow) above their children
//   2. relationships that skip layers get invisible bend points, so they run between symbols
//   3. the order inside each layer minimises crossings (barycenter sweeps + adjacent swaps)
//   4. symbols are aligned with their neighbours, so most relationships are straight vertical lines
//   5. every relationship is routed orthogonally: down from its upper symbol, along a horizontal track
//      in the channel between two layers, down into its lower symbol. Tracks are assigned so that
//      horizontal runs never overlap and cross as little as possible; attachment points are spread
//      along each side, ordered by where the other end is.
// Containers (system boundary, package, node, composite state) are laid out recursively and sized to
// what they contain. Coordinates are screen coordinates (y grows downwards).

#include <string>
#include <utility>
#include <vector>
#include "ea/core/Types.hpp"

namespace ea::layout {

struct LayoutNode {
    int id{0};
    int width{120};
    int height{80};
    int parent{0}; // id of the container drawn around this node, 0 for none
};

struct LayoutEdge {
    int id{0};
    int client{0};
    int supplier{0};
    bool clientAbove{true}; // which end the layering puts on top
};

struct NodePlacement {
    int id{0};
    int x{0}, y{0}, width{0}, height{0};
};

struct EdgeRoute {
    int id{0};
    // Bend points from the client to the supplier, without the two ends: the first and last points lie
    // straight above/below (or beside) the symbol they attach to, so the end segments are orthogonal.
    std::vector<std::pair<int, int>> points;
};

struct LayoutResult {
    std::vector<NodePlacement> nodes;
    std::vector<EdgeRoute> routes;
};

struct LayoutOptions {
    int nodeGap{76};         // horizontal space between symbols of a layer
    int dummyGap{20};        // space next to a relationship that passes through a layer
    int layerGap{78};        // minimum vertical space between layers
    int trackSpacing{14};    // between parallel horizontal runs in a channel
    int portSpacing{16};     // between attachment points on one side of a symbol
    int margin{40};
    int containerPadding{32};
    int containerTitle{36};
    int maxRowWidth{1800};   // unconnected parts wrap onto a new row past this width
    bool leftToRight{false}; // true for flow diagrams (Activity, UseCase, Statechart, Component, Deployment)
};

LayoutResult layered_layout(const std::vector<LayoutNode>& nodes, const std::vector<LayoutEdge>& edges,
                            const LayoutOptions& options = {});

// Layering direction of a relationship: false when the supplier belongs above the client
// (generalization, realization, «extend»).
bool client_above(ConnectorType type, const std::string& stereotype);

// Path encoding used by t_diagramlinks.Path ("x:y;" with EA's negative y) for a route
std::string to_ea_path(const std::vector<std::pair<int, int>>& points);

} // namespace ea::layout
