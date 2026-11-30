#ifdef NDEBUG
#undef NDEBUG
#endif
// PlantUML import (no Qt): class, use case, component, state and sequence diagrams; refusal of
// activity diagrams; all-or-nothing behaviour.
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include "ea/diagram/SequenceModel.hpp"
#include "ea/puml/PumlImport.hpp"
#include "ea/export/Exporters.hpp"

namespace fs = std::filesystem;
using namespace ea;

namespace {

std::string scalar(Repository& repo, const std::string& sql) {
    const std::string xml = repo.SQLQuery(sql);
    const auto a = xml.find("<n>"), b = xml.find("</n>");
    return a == std::string::npos ? "" : xml.substr(a + 3, b - a - 3);
}

int count(Repository& repo, const std::string& where) {
    return std::stoi(scalar(repo, "SELECT COUNT(*) AS n FROM " + where));
}

std::shared_ptr<Element> element(Repository& repo, int packageId, const std::string& name) {
    const std::string id = scalar(repo, "SELECT Object_ID AS n FROM t_object WHERE Name = '" + name + "' AND Package_ID IN "
                                        "(SELECT Package_ID FROM t_package WHERE Package_ID = " + std::to_string(packageId) +
                                        " OR Parent_ID = " + std::to_string(packageId) + ")");
    return id.empty() ? nullptr : repo.GetElementByID(std::stoi(id));
}

std::string connector_type(Repository& repo, int client, int supplier) {
    return scalar(repo, "SELECT Connector_Type AS n FROM t_connector WHERE Start_Object_ID = " + std::to_string(client) +
                            " AND End_Object_ID = " + std::to_string(supplier));
}

void print(const puml::ImportResult& r) {
    if (!r.ok) std::cerr << "    error: " << r.error << "\n";
    for (const auto& w : r.warnings) std::cerr << "    warning: " << w << "\n";
}

} // namespace

int main() {
    std::cout << "Running PlantUML import tests\n";
    const fs::path file = fs::temp_directory_path() / "onlyarchitect_test_puml.qea";
    fs::remove(file);
    Repository repo;
    assert(repo.CreateRepository(file.string()));
    const int root = repo.GetModels().GetAt(0)->GetPackageID();

    // --- class diagram
    {
        const char* text = R"(@startuml
title Flota de Barcos
' comment
skinparam classAttributeIconSize 0
package dominio {
  abstract class Barco <<entity>> {
    - nombre : String
    # eslora : double = 10.5
    + {static} contador : int
    + navegar(destino: String, nudos: int) : void
    + {abstract} capacidad() : int
  }
  class Velero extends Barco {
    int mastiles
    void izar(int metros)
  }
}
interface Motorizado
enum TipoCasco {
  MONOCASCO
  CATAMARAN,
}
class "Puerto Base" as Puerto
Barco <|-- Carguero
Carguero ..|> Motorizado
Puerto "1" *-- "0..*" Barco : amarra >
Barco --> TipoCasco
Carguero ..> Puerto : <<use>>
Barco : + hundir()
note right of Barco : Clase raíz
/' block
comment '/
@enduml)";
        auto r = puml::import_text(repo, root, text, "fallback");
        print(r);
        assert(r.ok);
        assert(r.diagrams == 1 && r.diagramIds.size() == 1);
        auto diagram = repo.GetDiagramByID(r.diagramIds[0]);
        assert(diagram && diagram->GetName() == "Flota de Barcos");
        assert(diagram->GetType() == DiagramType::Logical);
        auto pkg = repo.GetPackageByID(r.packageId);
        assert(pkg && pkg->GetName() == "Flota de Barcos");

        auto barco = element(repo, r.packageId, "Barco");
        auto velero = element(repo, r.packageId, "Velero");
        auto carguero = element(repo, r.packageId, "Carguero");
        auto motor = element(repo, r.packageId, "Motorizado");
        auto casco = element(repo, r.packageId, "TipoCasco");
        auto puerto = element(repo, r.packageId, "Puerto Base");
        assert(barco && velero && carguero && motor && casco && puerto);
        assert(barco->IsAbstract() && barco->GetStereotype() == "entity");
        assert(motor->GetType() == ObjectType::Interface);
        assert(casco->GetType() == ObjectType::Enumeration && casco->GetAttributes().size() == 2);
        assert(casco->GetAttributes().GetAt(1)->GetName() == "CATAMARAN");
        // Barco and Velero live in the "dominio" sub-package
        assert(repo.GetPackageByID(barco->GetPackageID())->GetName() == "dominio");

        assert(barco->GetAttributes().size() == 3);
        auto nombre = barco->GetAttributes().GetAt(0);
        assert(nombre->GetName() == "nombre" && nombre->GetType() == "String" && nombre->GetVisibility() == Scope::Private);
        auto eslora = barco->GetAttributes().GetAt(1);
        assert(eslora->GetVisibility() == Scope::Protected && eslora->GetDefault() == "10.5");
        assert(barco->GetAttributes().GetAt(2)->IsStatic());
        assert(barco->GetMethods().size() == 3); // navegar, capacidad, hundir
        auto navegar = barco->GetMethods().GetAt(0);
        assert(navegar->GetName() == "navegar" && navegar->GetParameters().size() == 2);
        assert(navegar->GetParameters()[1].name == "nudos" && navegar->GetParameters()[1].type == "int");
        assert(barco->GetMethods().GetAt(1)->IsAbstract() && barco->GetMethods().GetAt(1)->GetReturnType() == "int");
        // Java-style members
        assert(velero->GetAttributes().GetAt(0)->GetName() == "mastiles" && velero->GetAttributes().GetAt(0)->GetType() == "int");
        auto izar = velero->GetMethods().GetAt(0);
        assert(izar->GetName() == "izar" && izar->GetReturnType() == "void" && izar->GetParameters()[0].type == "int");

        assert(connector_type(repo, velero->GetElementID(), barco->GetElementID()) == "Generalization");
        assert(connector_type(repo, carguero->GetElementID(), barco->GetElementID()) == "Generalization");
        assert(connector_type(repo, carguero->GetElementID(), motor->GetElementID()) == "Realisation" ||
               connector_type(repo, carguero->GetElementID(), motor->GetElementID()) == "Realization");
        assert(connector_type(repo, puerto->GetElementID(), barco->GetElementID()) == "Aggregation" ||
               connector_type(repo, puerto->GetElementID(), barco->GetElementID()) == "Composition");
        assert(scalar(repo, "SELECT SourceCard AS n FROM t_connector WHERE Start_Object_ID = " + std::to_string(puerto->GetElementID())) == "1");
        assert(scalar(repo, "SELECT Name AS n FROM t_connector WHERE Start_Object_ID = " + std::to_string(puerto->GetElementID())) == "amarra");
        assert(connector_type(repo, barco->GetElementID(), casco->GetElementID()) == "Association");
        assert(connector_type(repo, carguero->GetElementID(), puerto->GetElementID()) == "Usage");
        assert(count(repo, "t_object WHERE Object_Type = 'Note' AND Note = 'Clase raíz'") == 1);

        // Every element is on the diagram, with a size, and parents sit above their children
        assert(diagram->GetDiagramObjects().size() == 7);
        assert(diagram->GetDiagramLinks().size() == 7);
        int barcoTop = 0, veleroTop = 0;
        for (size_t i = 0; i < diagram->GetDiagramObjects().size(); ++i) {
            auto o = diagram->GetDiagramObjects().GetAt(static_cast<short>(i));
            assert(o->GetRight() > o->GetLeft() && o->GetTop() > o->GetBottom());
            if (o->GetElementID() == barco->GetElementID()) barcoTop = -o->GetTop();
            if (o->GetElementID() == velero->GetElementID()) veleroTop = -o->GetTop();
        }
        assert(barcoTop < veleroTop);
        std::cout << "  [OK] class diagram\n";
    }

    // --- use case diagram
    {
        const char* text = R"(@startuml
left to right direction
actor Cliente as C
:Administrador: as Admin
rectangle Tienda {
  usecase (Comprar producto) as UC1
  (Pagar)
  (Iniciar sesión) as Login
}
C --> UC1
Admin -- (Pagar)
UC1 ..> (Pagar) : <<include>>
Login .> UC1 : extends
@enduml)";
        auto r = puml::import_text(repo, root, text, "Casos");
        print(r);
        assert(r.ok);
        auto diagram = repo.GetDiagramByID(r.diagramIds[0]);
        assert(diagram->GetType() == DiagramType::UseCase && diagram->GetName() == "Casos");
        auto cliente = element(repo, r.packageId, "Cliente");
        auto admin = element(repo, r.packageId, "Administrador");
        auto comprar = element(repo, r.packageId, "Comprar producto");
        auto pagar = element(repo, r.packageId, "Pagar");
        auto login = element(repo, r.packageId, "Iniciar sesión");
        auto tienda = element(repo, r.packageId, "Tienda");
        assert(cliente && admin && comprar && pagar && login && tienda);
        assert(cliente->GetType() == ObjectType::Actor && admin->GetType() == ObjectType::Actor);
        assert(comprar->GetType() == ObjectType::UseCase && pagar->GetType() == ObjectType::UseCase);
        assert(tienda->GetType() == ObjectType::Boundary);
        assert(scalar(repo, "SELECT Stereotype AS n FROM t_connector WHERE Start_Object_ID = " + std::to_string(comprar->GetElementID())) == "include");
        assert(scalar(repo, "SELECT Stereotype AS n FROM t_connector WHERE Start_Object_ID = " + std::to_string(login->GetElementID())) == "extend");
        // The boundary is drawn first (behind) and encloses its use cases
        auto first = diagram->GetDiagramObjects().GetAt(0);
        assert(first->GetElementID() == tienda->GetElementID());
        for (size_t i = 0; i < diagram->GetDiagramObjects().size(); ++i) {
            auto o = diagram->GetDiagramObjects().GetAt(static_cast<short>(i));
            if (o->GetElementID() != comprar->GetElementID()) continue;
            assert(o->GetLeft() > first->GetLeft() && o->GetRight() < first->GetRight());
            assert(o->GetTop() < first->GetTop() && o->GetBottom() > first->GetBottom());
        }
        std::cout << "  [OK] use case diagram\n";
    }

    // --- sequence diagram
    {
        const char* text = R"(@startuml Login
actor Usuario
participant "Servidor Web" as Web
database BD
Usuario -> Web : login(user, pass)
activate Web
Web -> BD : consultar()
BD --> Web : fila
alt credenciales válidas
  Web ->> Usuario : bienvenida
else inválidas
  Web -> Web : registrarFallo()
end
return token
@enduml)";
        auto r = puml::import_text(repo, root, text);
        print(r);
        assert(r.ok);
        auto diagram = repo.GetDiagramByID(r.diagramIds[0]);
        assert(diagram->GetType() == DiagramType::Sequence && diagram->GetName() == "Login");
        auto usuario = element(repo, r.packageId, "Usuario");
        auto web = element(repo, r.packageId, "Servidor Web");
        auto bd = element(repo, r.packageId, "BD");
        assert(usuario && web && bd);
        assert(web->GetType() == ObjectType::Lifeline && bd->GetStereotype() == "database");
        assert(count(repo, "t_connector WHERE Connector_Type = 'Sequence' AND DiagramID = " + std::to_string(diagram->GetDiagramID())) == 6);
        std::vector<std::shared_ptr<Connector>> messages;
        for (int n = 1; n <= 6; ++n) {
            const std::string id = scalar(repo, "SELECT Connector_ID AS n FROM t_connector WHERE SeqNo = " + std::to_string(n) +
                                                    " AND DiagramID = " + std::to_string(diagram->GetDiagramID()));
            messages.push_back(repo.GetConnectorByID(std::stoi(id)));
        }
        assert(messages[0]->GetName() == "login(user, pass)" && sequence::message_sort(*messages[0]) == sequence::MessageSort::Synchronous);
        assert(sequence::message_sort(*messages[2]) == sequence::MessageSort::Reply);
        assert(sequence::message_sort(*messages[3]) == sequence::MessageSort::Asynchronous);
        assert(messages[4]->GetClientID() == messages[4]->GetSupplierID()); // self message
        // "return" replies to the open call Usuario -> Web
        assert(sequence::message_sort(*messages[5]) == sequence::MessageSort::Reply);
        assert(messages[5]->GetClientID() == web->GetElementID() && messages[5]->GetSupplierID() == usuario->GetElementID());
        for (size_t k = 1; k < messages.size(); ++k) assert(sequence::message_y(*messages[k]) > sequence::message_y(*messages[k - 1]));
        auto alt = element(repo, r.packageId, "credenciales válidas");
        assert(alt && alt->GetType() == ObjectType::InteractionFragment && sequence::fragment_operator(alt->GetNType()) == "alt");
        std::cout << "  [OK] sequence diagram\n";
    }

    // --- state diagram and two diagrams in one file
    {
        const char* text = R"(@startuml
[*] --> Atracado
state "En navegación" as Nav
Atracado --> Nav : zarpar
Nav --> Atracado : atracar
Nav --> [*]
@enduml

@startuml
class A
class B
A --> B
@enduml)";
        auto r = puml::import_text(repo, root, text, "Estados");
        print(r);
        assert(r.ok && r.diagrams == 2);
        auto states = repo.GetDiagramByID(r.diagramIds[0]);
        assert(states->GetType() == DiagramType::Statechart);
        auto nav = element(repo, r.packageId, "En navegación");
        assert(nav && nav->GetType() == ObjectType::State);
        assert(count(repo, "t_connector WHERE Connector_Type = 'StateFlow' AND Name = 'zarpar'") == 1 ||
               count(repo, "t_connector WHERE Connector_Type = 'Transition' AND Name = 'zarpar'") == 1);
        assert(states->GetDiagramObjects().size() == 4); // initial, 2 states, final
        assert(repo.GetDiagramByID(r.diagramIds[1])->GetType() == DiagramType::Logical);
        std::cout << "  [OK] state diagram + multiple blocks\n";
    }

    // --- component diagram
    {
        auto r = puml::import_text(repo, root, "@startuml\nnode Servidor {\n  [API] as api\n  component Motor\n}\napi --> Motor\n[Cliente] ..> api : HTTP\n@enduml", "Despliegue");
        print(r);
        assert(r.ok);
        assert(repo.GetDiagramByID(r.diagramIds[0])->GetType() == DiagramType::Component);
        assert(element(repo, r.packageId, "Servidor")->GetType() == ObjectType::Node);
        assert(element(repo, r.packageId, "API")->GetType() == ObjectType::Component);
        std::cout << "  [OK] component diagram\n";
    }

    // --- round trip through the PlantUML exporter
    {
        auto first = puml::import_text(repo, root, "@startuml\nclass Casco {\n - material : String\n + reparar() : bool\n}\ninterface Flotante\nCasco ..|> Flotante\nCasco --> Motor : impulsa\nnote \"Nota de prueba\" as N1\nN1 .. Casco\n@enduml", "Original");
        print(first);
        assert(first.ok);
        auto diagram = repo.GetDiagramByID(first.diagramIds[0]);
        const std::string exported = PlantUMLExporter::ExportDiagram(*diagram, repo);
        auto again = puml::import_text(repo, root, exported, "Copia");
        print(again);
        assert(again.ok && again.warnings.empty());
        auto copy = repo.GetDiagramByID(again.diagramIds[0]);
        assert(copy->GetDiagramObjects().size() == diagram->GetDiagramObjects().size());
        assert(copy->GetDiagramLinks().size() == diagram->GetDiagramLinks().size());
        auto casco = element(repo, again.packageId, "Casco");
        assert(casco && casco->GetAttributes().size() == 1 && casco->GetMethods().size() == 1);
        assert(casco->GetAttributes().GetAt(0)->GetVisibility() == Scope::Private);
        assert(element(repo, again.packageId, "Flotante")->GetType() == ObjectType::Interface);
        std::cout << "  [OK] round trip with the exporter\n";
    }

    // --- refused / empty input leaves the repository unchanged
    {
        const int before = count(repo, "t_object");
        auto r = puml::import_text(repo, root, "@startuml\nstart\n:Hacer algo;\nstop\n@enduml");
        assert(!r.ok && r.error.find("actividad") != std::string::npos);
        auto empty = puml::import_text(repo, root, "@startmindmap\n* raíz\n@endmindmap");
        assert(!empty.ok);
        assert(count(repo, "t_object") == before);
        std::cout << "  [OK] activity refused, nothing written\n";
    }

    repo.CloseFile();
    fs::remove(file);
    std::cout << "All PlantUML import tests passed\n";
    return 0;
}
