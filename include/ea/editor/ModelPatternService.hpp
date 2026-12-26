#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include "ea/core/Types.hpp"
#include "ea/repository/Repository.hpp"

namespace ea::editor {

struct PatternDescriptor {
    std::string id;
    std::string category;
    std::string name;
    std::string summary;
    DiagramType diagramType{DiagramType::Logical};
    std::string kindKey; // key matching ea::uml_diagram_kinds(), or "package" for multi-diagram kits
    std::vector<std::string> includes;
    bool isMultiDiagram{false};
};

struct PatternResult {
    bool ok{false};
    int packageId{0};
    int diagramId{0};
    size_t elementsCreated{0};
    size_t connectorsCreated{0};
    size_t diagramsCreated{0};
    std::string error;
};

class ModelPatternService {
public:
    // Real UV-FEI template catalog (zero fake or duplicate entries)
    static const std::vector<PatternDescriptor>& catalog();
    static std::vector<PatternDescriptor> catalogForKind(const std::string& kindKey);
    static const PatternDescriptor* findById(const std::string& id);

    // Instantiates a template by catalog ID inside `parentPackageId` (or root model).
    static PatternResult instantiateById(Repository& repo, int parentPackageId,
                                         const std::string& patternId,
                                         const std::string& customName = "");

    // Populates an already-created blank diagram with a single-diagram template's elements and connectors.
    static PatternResult populateDiagram(Repository& repo, Diagram& diagram,
                                         int packageId, const std::string& patternId);

    // Legacy entry point preserved for backwards compatibility with existing callers/tests.
    static PatternResult instantiatePattern(Repository& repo, int parentPackageId,
                                            const std::string& category, const std::string& patternName);
};

} // namespace ea::editor
