#pragma once

// Practical, non-intrusive UML quality tips tailored to Software Engineering (UV — FEI) diagrams.
// Pure analysis over a Diagram + Repository: no Qt, no side effects.

#include <string>
#include <vector>
#include "ea/model/Diagram.hpp"
#include "ea/repository/Repository.hpp"

namespace ea::validation {

enum class SuggestionSeverity {
    Tip,     // Helpful polish before submitting (e.g. missing multiplicity or empty class)
    Warning  // Clear structural/layout problem (e.g. overlapping boxes, unconnected actor, unnamed message)
};

enum class SuggestionQuickFix {
    None,
    AutoLayout,
    EditElement,
    EditConnector
};

struct DiagramSuggestion {
    SuggestionSeverity severity{SuggestionSeverity::Tip};
    SuggestionQuickFix quickFix{SuggestionQuickFix::None};
    int elementId{0};
    int connectorId{0};
    std::string title;
    std::string detail;
};

// Inspects `diagram` and returns actionable tips and warnings ordered by severity (Warnings first).
std::vector<DiagramSuggestion> analyze_diagram(const Diagram& diagram, Repository& repo);

} // namespace ea::validation
