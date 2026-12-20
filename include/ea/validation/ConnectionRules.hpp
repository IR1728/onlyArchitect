#pragma once

// UML 2.x well-formedness rules for relationships (guiaSecuencia.md §1.1 "Validación UML",
// §3.2 "Al intentar crear una relación inválida ... no se crea la conexión").
//
// Pure functions over model entities: no persistence, no GUI. Element kinds the model does not
// recognise (ObjectType::Unknown, e.g. EA's Object, Part, Constraint) are given the benefit of
// the doubt, so models created by other tools are not flagged for what we cannot judge.

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "ea/core/Types.hpp"
#include "ea/model/Element.hpp"

namespace ea::validation {

struct RuleVerdict {
    bool allowed{true};
    std::string reason; // why it is not allowed, phrased for the user

    static RuleVerdict ok() { return {}; }
    static RuleVerdict violation(std::string why) { return {false, std::move(why)}; }
    explicit operator bool() const { return allowed; }
};

// Can a relationship of `type` go from `source` (client) to `target` (supplier)?
RuleVerdict check_connection(ConnectorType type, const Element& source, const Element& target);

using ElementLookup = std::function<std::shared_ptr<Element>(int elementId)>;

// Would a new generalization source -> target close a cycle in the inheritance hierarchy?
// Follows the Generalization connectors attached to each element.
bool creates_generalization_cycle(const Element& source, const Element& target, const ElementLookup& lookup);

// Everything a new relationship must satisfy: check_connection + no generalization cycles
RuleVerdict check_new_connection(ConnectorType type, const Element& source, const Element& target,
                                 const ElementLookup& lookup);

// UML multiplicity ("1", "0..1", "*", "1..*", "2..5"). Bounds that are expressions ("n", "[Max]")
// are accepted as such; only what is certainly wrong is rejected (e.g. "1..", "*..1", "5..2").
RuleVerdict check_multiplicity(const std::string& multiplicity);

// The multiplicities offered for an association end, with what each one means for the domain
struct MultiplicityPreset {
    std::string_view value;   // "0..1"
    std::string_view meaning; // "opcional: cero o uno"
};
std::span<const MultiplicityPreset> multiplicity_presets();

// Plain-language reading of a multiplicity ("uno o más", "entre 2 y 5"); empty if it is not valid
std::string describe_multiplicity(const std::string& multiplicity);

// Only association ends carry a multiplicity in UML (Association, Aggregation, Composition);
// a generalization, realization or dependency does not
bool has_end_multiplicity(ConnectorType type);

// The composite (whole) end of a composition: a part belongs to at most one whole at a time,
// so that end is "1" or "0..1" (UML 2.5.1 §9.5.3)
RuleVerdict check_composite_end(const std::string& multiplicity);

// Smart UML connector suggestion for a source → target pair in a given diagram context
struct ConnectorSuggestion {
    ConnectorType type{ConnectorType::Association};
    std::string stereotype;
    std::string label;
    std::string hint;
    bool recommended{false};
};

// Returns ordered, rule-validated connector suggestions between `source` and `target`.
// Every returned item passes check_new_connection(...).
std::vector<ConnectorSuggestion> suggest_connections(const Element& source, const Element& target,
                                                     DiagramType diagramType,
                                                     const ElementLookup& lookup = {});

} // namespace ea::validation
