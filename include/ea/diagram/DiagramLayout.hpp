#pragma once

#include <memory>
#include <vector>
#include "ea/model/Diagram.hpp"
#include "ea/repository/Repository.hpp"

namespace ea {

enum class LayoutAlgorithm {
    Layered, // layers + orthogonal routes (fewest diagonal and crossing lines); the default
    ForceDirected,
    Hierarchical,
    Grid
};

class DiagramLayout {
public:
    static void Layout(Diagram& diagram, Repository& repo, LayoutAlgorithm algo = LayoutAlgorithm::Layered);
    // Rewrites the symbols' bounds and the relationships' bend points (DiagramLink Path). Interaction
    // (sequence) diagrams are left alone: their geometry is their meaning. Returns false when nothing was done.
    static bool LayeredLayout(Diagram& diagram, Repository& repo);
    // Aligns sequence lifelines horizontally with uniform gaps and spaces messages vertically in SeqNo order.
    static bool SequenceLayout(Diagram& diagram, Repository& repo);
    static void ForceDirectedLayout(Diagram& diagram, Repository& repo, int iterations = 100);
    static void HierarchicalLayout(Diagram& diagram, Repository& repo);
    static void GridLayout(Diagram& diagram, int columns = 4, int cell_w = 200, int cell_h = 120);
};

} // namespace ea
