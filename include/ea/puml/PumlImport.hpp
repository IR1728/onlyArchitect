#pragma once

// Import of PlantUML text (https://plantuml.com) into the repository. No Qt: any front end can use it.
//
// Supported diagrams and what each brings into the model:
//   class      class / abstract class / interface / enum / annotation / entity / struct / exception,
//              members ({static}, {abstract}, visibility, "name : type", "type name", methods with
//              parameters), "A : member" lines, relations (<|-- ..|> *-- o-- --> ..> -- ..) with
//              multiplicities and labels, packages / namespaces (created as packages), notes
//   use case   actor / usecase, ":Actor:" and "(Use case)" shorthands, <<include>> / <<extend>>,
//              rectangle { ... } as system boundary
//   component  component / node / artifact / database / interface, "[Component]" shorthand
//   state      state, [*] (initial and final), transitions with events
//   sequence   participant / actor / boundary / control / entity / database / collections / queue,
//              synchronous (->), asynchronous (->>), reply (-->) and self messages, "return",
//              combined fragments (alt / opt / loop / par / break / critical / group ... end)
// Activity diagrams (new syntax) are refused with a clear error. Each @startuml ... @enduml block
// becomes one diagram, laid out automatically (PlantUML text carries no coordinates).

#include <string>
#include <string_view>
#include <vector>
#include "ea/repository/Repository.hpp"

namespace ea::puml {

struct ImportResult {
    bool ok{false};
    std::string error;                  // why nothing was imported
    bool repositoryReloadNeeded{false}; // a write failed mid-way and was rolled back: reopen the file
    size_t packages{0}, elements{0}, relationships{0}, diagrams{0};
    std::vector<std::string> warnings;  // lines that were skipped
    std::vector<int> diagramIds;        // diagrams created, in document order
    int packageId{0};                   // package created to hold the import
};

// Imports `text` into a new package (named after the first title, or `defaultName`) under
// `targetPackageId`. All or nothing: everything is parsed first, then written in one transaction.
ImportResult import_text(Repository& repo, int targetPackageId, std::string_view text, const std::string& defaultName = "PlantUML");
ImportResult import_file(Repository& repo, int targetPackageId, const std::string& path);

} // namespace ea::puml
