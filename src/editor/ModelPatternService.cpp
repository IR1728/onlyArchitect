#include "ea/editor/ModelPatternService.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/model/Attribute.hpp"
#include "ea/model/Method.hpp"
#include <algorithm>
#include <cctype>

namespace ea::editor {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains(const std::string& haystack, const std::string& needle) {
    return lower(haystack).find(lower(needle)) != std::string::npos;
}

DiagramType diagramTypeForCategory(const std::string& category, const std::string& patternName) {
    const std::string text = category + " " + patternName;
    if (contains(text, "use case")) return DiagramType::UseCase;
    if (contains(text, "sequence")) return DiagramType::Sequence;
    if (contains(text, "activity")) return DiagramType::Activity;
    if (contains(text, "state machine")) return DiagramType::Statechart;
    if (contains(text, "component")) return DiagramType::Component;
    if (contains(text, "package")) return DiagramType::Package;
    if (contains(text, "object")) return DiagramType::Object;
    if (contains(text, "composite")) return DiagramType::CompositeStructure;
    if (contains(text, "communication")) return DiagramType::Communication;
    if (contains(text, "deployment")) return DiagramType::Deployment;
    return DiagramType::Logical;
}

struct PatternBuilder {
    Repository& repo;
    Diagram& diag;
    int pkgId{0};
    size_t elemCount{0};
    size_t connCount{0};

    std::shared_ptr<Element> addBox(const std::string& name, ObjectType type, int left, int top, int width, int height,
                                    const std::string& stereotype = "", const std::string& notes = "", int ntype = 0) {
        Element e;
        e.SetName(name);
        e.SetType(type);
        e.SetPackageID(pkgId);
        e.SetStereotype(stereotype);
        e.SetNotes(notes);
        if (ntype != 0) {
            e.SetNType(ntype);
        } else if (type == ObjectType::InitialNode) {
            e.SetNType(diag.GetType() == DiagramType::Statechart ? 3 : 100);
        } else if (type == ObjectType::FinalState) {
            e.SetNType(diag.GetType() == DiagramType::Statechart ? 4 : 101);
        }
        auto saved = repo.AddElement(e);
        if (!saved) return nullptr;

        auto dobj = std::make_shared<DiagramObject>();
        dobj->SetDiagramID(diag.GetDiagramID());
        dobj->SetElementID(saved->GetElementID());
        dobj->SetLeft(left);
        dobj->SetTop(-top);
        dobj->SetRight(left + width);
        dobj->SetBottom(-(top + height));
        repo.AddElementToDiagram(diag, dobj);
        ++elemCount;
        return saved;
    }

    void addAttr(const std::shared_ptr<Element>& elem, const std::string& name, const std::string& type,
                 Scope vis = Scope::Private) {
        if (!elem) return;
        auto attr = std::make_shared<Attribute>();
        attr->SetName(name);
        attr->SetType(type);
        attr->SetVisibility(vis);
        elem->GetAttributes().AddExisting(attr);
    }

    void addMethod(const std::shared_ptr<Element>& elem, const std::string& name, const std::string& returnType,
                   Scope vis = Scope::Public) {
        if (!elem) return;
        auto op = std::make_shared<Method>();
        op->SetName(name);
        op->SetReturnType(returnType);
        op->SetVisibility(vis);
        elem->GetMethods().AddExisting(op);
    }

    std::shared_ptr<Connector> connect(const std::shared_ptr<Element>& from, const std::shared_ptr<Element>& to,
                                       ConnectorType type, const std::string& name = "",
                                       const std::string& stereotype = "",
                                       const std::string& clientMult = "",
                                       const std::string& supplierMult = "",
                                       const std::string& clientRole = "",
                                       const std::string& supplierRole = "") {
        if (!from || !to) return nullptr;
        Connector c;
        c.SetClientID(from->GetElementID());
        c.SetSupplierID(to->GetElementID());
        c.SetType(type);
        c.SetName(name);
        c.SetStereotype(stereotype);
        if (!clientMult.empty()) c.SetClientMultiplicity(clientMult);
        if (!supplierMult.empty()) c.SetSupplierMultiplicity(supplierMult);
        if (!clientRole.empty()) c.SetClientRole(clientRole);
        if (!supplierRole.empty()) c.SetSupplierRole(supplierRole);
        auto saved = repo.AddConnector(c);
        if (!saved) return nullptr;

        auto link = std::make_shared<DiagramLink>();
        link->SetDiagramID(diag.GetDiagramID());
        link->SetConnectorID(saved->GetConnectorID());
        repo.AddConnectorToDiagram(diag, link);
        ++connCount;
        return saved;
    }

    std::shared_ptr<Connector> message(const std::shared_ptr<Element>& from, const std::shared_ptr<Element>& to,
                                       const std::string& label, int seqNo, int yPos,
                                       sequence::MessageSort sort = sequence::MessageSort::Synchronous) {
        if (!from || !to) return nullptr;
        Connector c;
        c.SetClientID(from->GetElementID());
        c.SetSupplierID(to->GetElementID());
        c.SetType(ConnectorType::Message);
        c.SetName(label);
        c.SetSequenceNo(seqNo);
        c.SetDiagramID(diag.GetDiagramID());
        sequence::set_message_y(c, yPos);
        sequence::set_message_sort(c, sort);
        auto saved = repo.AddConnector(c);
        if (!saved) return nullptr;

        auto link = std::make_shared<DiagramLink>();
        link->SetDiagramID(diag.GetDiagramID());
        link->SetConnectorID(saved->GetConnectorID());
        repo.AddConnectorToDiagram(diag, link);
        ++connCount;
        return saved;
    }
};

std::shared_ptr<Package> resolveTargetPackage(Repository& repo, int parentPackageId, const std::string& pkgName) {
    if (parentPackageId > 0 && repo.GetPackageByID(parentPackageId)) {
        return repo.CreatePackage(parentPackageId, pkgName);
    }
    if (repo.GetModels().size() > 0 && repo.GetModels().GetAt(0)) {
        return repo.CreatePackage(repo.GetModels().GetAt(0)->GetPackageID(), pkgName);
    }
    return repo.CreateModel(pkgName);
}

void buildTemplateContent(PatternBuilder& b, const std::string& patternId) {
    if (patternId == "uc_sistema_uv") {
        b.addBox("Sistema", ObjectType::Boundary, 225, 45, 505, 365);
        auto usuario = b.addBox("Usuario", ObjectType::Actor, 45, 90, 110, 105);
        auto admin = b.addBox("Administrador", ObjectType::Actor, 45, 290, 110, 105);
        auto ucOp = b.addBox("Registrar Operación", ObjectType::UseCase, 265, 90, 190, 66);
        auto ucAuth = b.addBox("Iniciar Sesión", ObjectType::UseCase, 520, 155, 175, 66);
        auto ucAyuda = b.addBox("Consultar Ayuda", ObjectType::UseCase, 265, 205, 180, 64);
        auto ucRep = b.addBox("Generar Reporte", ObjectType::UseCase, 265, 310, 190, 66);
        b.connect(usuario, ucOp, ConnectorType::Association);
        b.connect(admin, ucRep, ConnectorType::Association);
        b.connect(ucOp, ucAuth, ConnectorType::UseCaseLink, "", "include");
        b.connect(ucRep, ucAuth, ConnectorType::UseCaseLink, "", "include");
        b.connect(ucAyuda, ucOp, ConnectorType::UseCaseLink, "", "extend");
        return;
    }

    if (patternId == "cls_dominio") {
        auto usuario = b.addBox("Usuario", ObjectType::Class, 60, 100, 200, 130);
        if (usuario) {
            b.addAttr(usuario, "id", "int");
            b.addAttr(usuario, "nombre", "string");
            b.addAttr(usuario, "correo", "string");
            b.addMethod(usuario, "autenticar", "bool");
            b.repo.SaveElement(*usuario);
        }
        auto pedido = b.addBox("Pedido", ObjectType::Class, 350, 100, 200, 130);
        if (pedido) {
            b.addAttr(pedido, "folio", "int");
            b.addAttr(pedido, "fecha", "DateTime");
            b.addAttr(pedido, "estado", "string");
            b.addMethod(pedido, "calcularTotal", "double");
            b.repo.SaveElement(*pedido);
        }
        auto detalle = b.addBox("DetallePedido", ObjectType::Class, 640, 100, 205, 130);
        if (detalle) {
            b.addAttr(detalle, "cantidad", "int");
            b.addAttr(detalle, "precioUnitario", "double");
            b.addMethod(detalle, "subtotal", "double");
            b.repo.SaveElement(*detalle);
        }
        b.connect(usuario, pedido, ConnectorType::Association, "realiza", "", "1", "0..*");
        b.connect(pedido, detalle, ConnectorType::Composition, "contiene", "", "1", "1..*");
        return;
    }

    if (patternId == "cls_mvc_capas") {
        auto vista = b.addBox("VistaPrincipal", ObjectType::Class, 50, 85, 205, 155, "boundary");
        if (vista) {
            b.addAttr(vista, "formulario", "string");
            b.addMethod(vista, "mostrarDatos", "void");
            b.addMethod(vista, "capturarEntrada", "void");
            b.repo.SaveElement(*vista);
        }
        auto ctrl = b.addBox("ControladorModulo", ObjectType::Class, 320, 85, 215, 155, "control");
        if (ctrl) {
            b.addAttr(ctrl, "repositorio", "IRepositorio");
            b.addMethod(ctrl, "validarDatos", "bool");
            b.addMethod(ctrl, "guardarRegistro", "bool");
            b.repo.SaveElement(*ctrl);
        }
        auto iface = b.addBox("IRepositorio", ObjectType::Interface, 605, 55, 205, 115);
        if (iface) {
            b.addMethod(iface, "guardar", "bool");
            b.addMethod(iface, "buscarPorId", "Entidad");
            b.repo.SaveElement(*iface);
        }
        auto sqlRepo = b.addBox("RepositorioSQL", ObjectType::Class, 605, 225, 205, 155);
        if (sqlRepo) {
            b.addAttr(sqlRepo, "conexion", "string");
            b.addMethod(sqlRepo, "guardar", "bool");
            b.addMethod(sqlRepo, "buscarPorId", "Entidad");
            b.repo.SaveElement(*sqlRepo);
        }
        b.connect(vista, ctrl, ConnectorType::Association, "notifica");
        b.connect(ctrl, iface, ConnectorType::Dependency, "usa");
        b.connect(sqlRepo, iface, ConnectorType::Realization);
        return;
    }

    if (patternId == "seq_bce") {
        auto actor = b.addBox("Usuario", ObjectType::Actor, 60, 50, 90, 390);
        auto boundary = b.addBox("VistaFormulario", ObjectType::Lifeline, 250, 50, 130, 390, "boundary");
        auto control = b.addBox("ControladorCaso", ObjectType::Lifeline, 470, 50, 135, 390, "control");
        auto entity = b.addBox("RepositorioBD", ObjectType::Lifeline, 695, 50, 130, 390, "entity");
        b.message(actor, boundary, "ingresarDatos()", 1, 145);
        b.message(boundary, control, "procesarSolicitud()", 2, 195);
        b.message(control, entity, "guardarEntidad()", 3, 245);
        b.message(entity, control, "ok", 4, 295, sequence::MessageSort::Reply);
        b.message(control, boundary, "mostrarConfirmación()", 5, 345, sequence::MessageSort::Reply);
        b.message(boundary, actor, "resultado", 6, 395, sequence::MessageSort::Reply);
        return;
    }

    if (patternId == "seq_login") {
        auto actor = b.addBox("Usuario", ObjectType::Actor, 60, 50, 90, 370);
        auto login = b.addBox("PantallaLogin", ObjectType::Lifeline, 250, 50, 125, 370, "boundary");
        auto auth = b.addBox("ServicioAuth", ObjectType::Lifeline, 465, 50, 125, 370, "control");
        auto db = b.addBox("BaseDeDatos", ObjectType::Lifeline, 680, 50, 125, 370, "entity");
        b.message(actor, login, "enviarCredenciales()", 1, 150);
        b.message(login, auth, "autenticar(usuario, clave)", 2, 205);
        b.message(auth, db, "consultarUsuario()", 3, 260);
        b.message(db, auth, "datosCuenta", 4, 315, sequence::MessageSort::Reply);
        b.message(auth, login, "tokenSesión", 5, 370, sequence::MessageSort::Reply);
        return;
    }

    if (patternId == "act_decision") {
        auto init = b.addBox("", ObjectType::InitialNode, 70, 145, 30, 30);
        auto recibir = b.addBox("Recibir Solicitud", ObjectType::Action, 155, 130, 155, 60);
        auto dec = b.addBox("¿Datos válidos?", ObjectType::Decision, 375, 135, 50, 50);
        auto guardar = b.addBox("Guardar en BD", ObjectType::Action, 505, 65, 160, 60);
        auto error = b.addBox("Mostrar Errores", ObjectType::Action, 505, 195, 160, 60);
        auto fin = b.addBox("", ObjectType::FinalState, 735, 145, 30, 30);
        b.connect(init, recibir, ConnectorType::ControlFlow);
        b.connect(recibir, dec, ConnectorType::ControlFlow);
        b.connect(dec, guardar, ConnectorType::ControlFlow, "[sí]");
        b.connect(dec, error, ConnectorType::ControlFlow, "[no]");
        b.connect(guardar, fin, ConnectorType::ControlFlow);
        b.connect(error, fin, ConnectorType::ControlFlow);
        return;
    }

    if (patternId == "act_paralelo") {
        auto init = b.addBox("", ObjectType::InitialNode, 55, 155, 30, 30);
        auto conf = b.addBox("Confirmar Pedido", ObjectType::Action, 130, 140, 150, 60);
        auto fork = b.addBox("", ObjectType::ForkNode, 330, 105, 12, 130);
        auto pago = b.addBox("Procesar Pago", ObjectType::Action, 395, 75, 165, 60);
        auto inv = b.addBox("Reservar Inventario", ObjectType::Action, 395, 205, 165, 60);
        auto join = b.addBox("", ObjectType::JoinNode, 615, 105, 12, 130);
        auto notif = b.addBox("Enviar Confirmación", ObjectType::Action, 675, 140, 165, 60);
        auto fin = b.addBox("", ObjectType::FinalState, 885, 155, 30, 30);
        b.connect(init, conf, ConnectorType::ControlFlow);
        b.connect(conf, fork, ConnectorType::ControlFlow);
        b.connect(fork, pago, ConnectorType::ControlFlow);
        b.connect(fork, inv, ConnectorType::ControlFlow);
        b.connect(pago, join, ConnectorType::ControlFlow);
        b.connect(inv, join, ConnectorType::ControlFlow);
        b.connect(join, notif, ConnectorType::ControlFlow);
        b.connect(notif, fin, ConnectorType::ControlFlow);
        return;
    }

    if (patternId == "comp_capas") {
        auto ui = b.addBox("Frontend Web / App", ObjectType::Component, 60, 120, 200, 90, "component");
        auto api = b.addBox("API REST / Negocio", ObjectType::Component, 345, 120, 200, 90, "component");
        auto db = b.addBox("Capa de Datos / BD", ObjectType::Component, 630, 120, 200, 90, "component");
        b.connect(ui, api, ConnectorType::Dependency, "HTTPS / JSON");
        b.connect(api, db, ConnectorType::Dependency, "SQL / ORM");
        return;
    }

    if (patternId == "deploy_web") {
        auto clientNode = b.addBox("Dispositivo Cliente", ObjectType::Device, 40, 80, 260, 190, "device");
        b.addBox("app_cliente.js", ObjectType::Artifact, 95, 155, 150, 65, "artifact");
        auto appNode = b.addBox("Servidor de Aplicación", ObjectType::ExecutionEnvironment, 370, 80, 260, 190, "server");
        b.addBox("api_servicio.jar", ObjectType::Artifact, 425, 155, 150, 65, "artifact");
        auto dbNode = b.addBox("Servidor de Base de Datos", ObjectType::Device, 700, 80, 260, 190, "database");
        b.addBox("postgres_db", ObjectType::Artifact, 755, 155, 150, 65, "artifact");
        b.connect(clientNode, appNode, ConnectorType::Association, "HTTPS / TLS");
        b.connect(appNode, dbNode, ConnectorType::Association, "SQL / TCP");
        return;
    }

    if (patternId == "state_ciclo") {
        auto init = b.addBox("", ObjectType::InitialNode, 55, 145, 30, 30);
        auto draft = b.addBox("Borrador", ObjectType::State, 135, 125, 145, 70);
        auto review = b.addBox("En Revisión", ObjectType::State, 355, 125, 145, 70);
        auto approved = b.addBox("Aprobado", ObjectType::State, 585, 65, 145, 65);
        auto rejected = b.addBox("Rechazado", ObjectType::State, 585, 190, 145, 65);
        auto fin = b.addBox("", ObjectType::FinalState, 795, 145, 30, 30);
        b.connect(init, draft, ConnectorType::Transition);
        b.connect(draft, review, ConnectorType::Transition, "enviar");
        b.connect(review, approved, ConnectorType::Transition, "aprobar");
        b.connect(review, rejected, ConnectorType::Transition, "rechazar");
        b.connect(approved, fin, ConnectorType::Transition);
        b.connect(rejected, draft, ConnectorType::Transition, "corregir");
        return;
    }
}

} // namespace

const std::vector<PatternDescriptor>& ModelPatternService::catalog() {
    static const std::vector<PatternDescriptor> kCatalog = {
        {
            "uc_sistema_uv",
            "Casos de Uso",
            "Sistema con Actores y Frontera",
            "Plantilla base de requisitos con frontera del sistema, actores principal/administrador y relaciones «include» / «extend».",
            DiagramType::UseCase,
            "use_case",
            {"Frontera: Sistema", "2 Actores: Usuario, Administrador", "4 Casos de Uso principales", "Asociaciones + «include» + «extend»"},
            false
        },
        {
            "cls_dominio",
            "Clases",
            "Modelo de Dominio con Multiplicidades",
            "Diagrama de clases de dominio con atributos tipados, métodos, asociación (1 a 0..*) y composición (1 a 1..*).",
            DiagramType::Logical,
            "class",
            {"3 Clases: Usuario, Pedido, DetallePedido", "Atributos privados y operaciones públicas", "Multiplicidades 1, 0..* y 1..*", "Asociación + Composición"},
            false
        },
        {
            "cls_mvc_capas",
            "Clases",
            "Arquitectura en Capas / MVC",
            "Separación clásica Vista («boundary»), Controlador («control»), interfaz IRepositorio y su implementación RepositorioSQL.",
            DiagramType::Logical,
            "class",
            {"VistaPrincipal «boundary»", "ControladorModulo «control»", "IRepositorio «interface» + RepositorioSQL", "Asociación, Dependencia y Realización"},
            false
        },
        {
            "seq_bce",
            "Secuencia",
            "Flujo BCE (Actor → Vista → Controlador → Entidad)",
            "Estructura recomendada para documentación SAD/SRS con llamadas síncronas y flechas punteadas de respuesta.",
            DiagramType::Sequence,
            "sequence",
            {"Actor: Usuario", "3 Líneas de vida: VistaFormulario, ControladorCaso, RepositorioBD", "6 Mensajes numerados (llamadas + retornos)"},
            false
        },
        {
            "seq_login",
            "Secuencia",
            "Inicio de Sesión / Autenticación",
            "Flujo típico de autenticación con pantalla de login, servicio de autenticación y consulta a base de datos.",
            DiagramType::Sequence,
            "sequence",
            {"Actor: Usuario", "PantallaLogin, ServicioAuth, BaseDeDatos", "5 Mensajes numerados (llamadas + retornos)"},
            false
        },
        {
            "act_decision",
            "Actividad",
            "Flujo con Decisiones y Guardas",
            "Proceso básico con nodo inicial, validación mediante rombo de decisión y dos ramas con guardas [sí] / [no].",
            DiagramType::Activity,
            "activity",
            {"Nodo inicial y nodo final", "3 Acciones: Recibir Solicitud, Guardar en BD, Mostrar Errores", "Decisión ¿Datos válidos? con guardas [sí]/[no]"},
            false
        },
        {
            "act_paralelo",
            "Actividad",
            "Flujo Paralelo (Fork / Join)",
            "Modela tareas concurrentes usando barras reales de sincronización Fork y Join (ej. pago e inventario en paralelo).",
            DiagramType::Activity,
            "activity",
            {"Nodo inicial y nodo final", "4 Acciones de proceso", "Barra ForkNode y barra JoinNode"},
            false
        },
        {
            "comp_capas",
            "Componentes",
            "Arquitectura 3 Capas",
            "Vista lógica de componentes para sistemas web/móvil: presentación, API REST/negocio y capa de datos.",
            DiagramType::Component,
            "component",
            {"Frontend Web / App", "API REST / Negocio", "Capa de Datos / BD", "Dependencias HTTPS/JSON y SQL/ORM"},
            false
        },
        {
            "deploy_web",
            "Despliegue",
            "Cliente + Servidor API + Base de Datos",
            "Topología física de despliegue con nodos reales (Device / ExecutionEnvironment), artefactos internos y protocolos.",
            DiagramType::Deployment,
            "deployment",
            {"Dispositivo Cliente + app_cliente.js", "Servidor de Aplicación + api_servicio.jar", "Servidor de Base de Datos + postgres_db", "Enlaces HTTPS/TLS y SQL/TCP"},
            false
        },
        {
            "state_ciclo",
            "Estados",
            "Ciclo de Vida (Borrador → Revisión → Aprobado/Rechazado)",
            "Máquina de estados ideal para solicitudes, documentos o tareas con retroalimentación para corrección.",
            DiagramType::Statechart,
            "state_machine",
            {"Estado inicial y estado final", "4 Estados: Borrador, En Revisión, Aprobado, Rechazado", "Transiciones etiquetadas (incluye retorno a corregir)"},
            false
        },
        {
            "proyecto_uv_sad",
            "Entregas UV (FEI)",
            "Proyecto Completo UV (SAD / SRS — 4 vistas)",
            "Genera en un clic la estructura de paquetes lista para entregas de Ingeniería de Software con 4 diagramas poblados.",
            DiagramType::Package,
            "package",
            {"1. Casos de Uso (Sistema con Actores y Frontera)", "2. Modelo de Dominio y Clases (Multiplicidades)", "3. Diagramas de Secuencia (Flujo BCE)", "4. Arquitectura y Despliegue (Cliente/API/BD)"},
            true
        }
    };
    return kCatalog;
}

std::vector<PatternDescriptor> ModelPatternService::catalogForKind(const std::string& kindKey) {
    std::vector<PatternDescriptor> out;
    for (const auto& p : catalog()) {
        if (!p.isMultiDiagram && p.kindKey == kindKey) out.push_back(p);
    }
    return out;
}

const PatternDescriptor* ModelPatternService::findById(const std::string& id) {
    for (const auto& p : catalog()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

PatternResult ModelPatternService::populateDiagram(Repository& repo, Diagram& diagram,
                                                   int packageId, const std::string& patternId) {
    PatternResult result;
    if (!repo.IsOpen()) {
        result.error = "No hay un repositorio abierto.";
        return result;
    }
    const auto* desc = findById(patternId);
    if (!desc || desc->isMultiDiagram) {
        result.error = "Plantilla no válida para poblar un solo diagrama.";
        return result;
    }
    PatternBuilder b{repo, diagram, packageId, 0, 0};
    buildTemplateContent(b, desc->id);
    result.ok = true;
    result.packageId = packageId;
    result.diagramId = diagram.GetDiagramID();
    result.elementsCreated = b.elemCount;
    result.connectorsCreated = b.connCount;
    result.diagramsCreated = 1;
    return result;
}

PatternResult ModelPatternService::instantiateById(Repository& repo, int parentPackageId,
                                                   const std::string& patternId,
                                                   const std::string& customName) {
    PatternResult result;
    if (!repo.IsOpen()) {
        result.error = "No hay un repositorio abierto. Abre o crea un proyecto (.qea) primero.";
        return result;
    }
    const auto* desc = findById(patternId);
    if (!desc) {
        result.error = "Plantilla desconocida: " + patternId;
        return result;
    }

    if (desc->id == "proyecto_uv_sad") {
        const std::string rootName = customName.empty() ? "Arquitectura del Sistema (SAD)" : customName;
        auto rootPkg = resolveTargetPackage(repo, parentPackageId, rootName);
        if (!rootPkg) {
            result.error = "No se pudo crear el paquete raíz del proyecto UV: " + repo.GetLastError();
            return result;
        }
        struct SubSpec { const char* pkg; const char* diag; const char* tplId; DiagramType type; };
        const SubSpec specs[] = {
            {"1. Casos de Uso", "Casos de Uso del Sistema", "uc_sistema_uv", DiagramType::UseCase},
            {"2. Modelo de Dominio y Clases", "Modelo de Dominio", "cls_dominio", DiagramType::Logical},
            {"3. Diagramas de Secuencia", "Flujo Principal (BCE)", "seq_bce", DiagramType::Sequence},
            {"4. Arquitectura y Despliegue", "Despliegue del Sistema", "deploy_web", DiagramType::Deployment},
        };
        result.packageId = rootPkg->GetPackageID();
        for (const auto& s : specs) {
            auto sub = repo.CreatePackage(rootPkg->GetPackageID(), s.pkg);
            if (!sub) continue;
            auto diag = repo.CreateDiagram(sub->GetPackageID(), s.diag, s.type);
            if (!diag) continue;
            PatternBuilder b{repo, *diag, sub->GetPackageID(), 0, 0};
            buildTemplateContent(b, s.tplId);
            if (result.diagramId == 0) result.diagramId = diag->GetDiagramID();
            result.elementsCreated += b.elemCount;
            result.connectorsCreated += b.connCount;
            ++result.diagramsCreated;
        }
        result.ok = (result.diagramsCreated > 0);
        if (!result.ok) result.error = "No se pudieron crear los diagramas del paquete SAD.";
        return result;
    }

    const std::string title = customName.empty() ? desc->name : customName;
    std::shared_ptr<Package> targetPkg;
    if (parentPackageId > 0) targetPkg = repo.GetPackageByID(parentPackageId);
    if (!targetPkg) targetPkg = resolveTargetPackage(repo, 0, title);
    if (!targetPkg) {
        result.error = "No se pudo crear o localizar el paquete destino: " + repo.GetLastError();
        return result;
    }
    auto diag = repo.CreateDiagram(targetPkg->GetPackageID(), title, desc->diagramType);
    if (!diag) {
        result.error = "No se pudo crear el diagrama para la plantilla: " + repo.GetLastError();
        return result;
    }
    return populateDiagram(repo, *diag, targetPkg->GetPackageID(), desc->id);
}

PatternResult ModelPatternService::instantiatePattern(Repository& repo, int parentPackageId,
                                                      const std::string& category, const std::string& patternName) {
    PatternResult result;
    if (!repo.IsOpen()) {
        result.error = "No hay un repositorio abierto. Abre o crea un proyecto (.qea) primero.";
        return result;
    }

    const std::string name = patternName.empty() ? "Nuevo Modelo UML" : patternName;
    auto pkg = resolveTargetPackage(repo, parentPackageId, name);
    if (!pkg) {
        result.error = "No se pudo crear el paquete para el patrón: " + repo.GetLastError();
        return result;
    }

    const DiagramType dType = diagramTypeForCategory(category, name);
    auto diag = repo.CreateDiagram(pkg->GetPackageID(), name, dType);
    if (!diag) {
        result.error = "No se pudo crear el diagrama para el patrón: " + repo.GetLastError();
        return result;
    }

    PatternBuilder b{repo, *diag, pkg->GetPackageID(), 0, 0};

    switch (dType) {
        case DiagramType::UseCase: {
            b.addBox("Sistema", ObjectType::Boundary, 240, 60, 380, 300);
            auto actor = b.addBox("Usuario", ObjectType::Actor, 70, 140, 70, 100);
            auto uc1 = b.addBox("Caso de Uso Principal", ObjectType::UseCase, 290, 120, 170, 70);
            auto uc2 = b.addBox("Caso de Uso Auxiliar", ObjectType::UseCase, 420, 240, 170, 70);
            b.connect(actor, uc1, ConnectorType::Association);
            if (contains(name, "extend")) {
                b.connect(uc2, uc1, ConnectorType::UseCaseLink, "", "extend");
            } else {
                b.connect(uc1, uc2, ConnectorType::UseCaseLink, "", "include");
            }
            break;
        }
        case DiagramType::Sequence: {
            auto client = b.addBox("Cliente", ObjectType::Lifeline, 80, 60, 110, 340);
            auto service = b.addBox("Servicio", ObjectType::Lifeline, 300, 60, 110, 340);
            auto repoObj = b.addBox("Repositorio", ObjectType::Lifeline, 520, 60, 110, 340);
            b.message(client, service, "solicitar()", 1, 150);
            b.message(service, repoObj, "consultar()", 2, 210);
            b.message(repoObj, service, "resultado", 3, 270, sequence::MessageSort::Reply);
            b.message(service, client, "respuesta", 4, 330, sequence::MessageSort::Reply);
            break;
        }
        case DiagramType::Activity: {
            auto init = b.addBox("", ObjectType::InitialNode, 80, 145, 30, 30);
            auto act1 = b.addBox("Recibir Entrada", ObjectType::Action, 170, 130, 150, 60);
            auto dec = b.addBox("Valido?", ObjectType::Decision, 380, 135, 50, 50);
            auto act2 = b.addBox("Procesar", ObjectType::Action, 490, 130, 150, 60);
            auto fin = b.addBox("", ObjectType::FinalState, 700, 145, 30, 30);
            b.connect(init, act1, ConnectorType::ControlFlow);
            b.connect(act1, dec, ConnectorType::ControlFlow);
            b.connect(dec, act2, ConnectorType::ControlFlow, "[si]");
            b.connect(act2, fin, ConnectorType::ControlFlow);
            break;
        }
        case DiagramType::Statechart:
            buildTemplateContent(b, "state_ciclo");
            break;
        case DiagramType::Component:
            buildTemplateContent(b, "comp_capas");
            break;
        case DiagramType::Deployment:
            buildTemplateContent(b, "deploy_web");
            break;
        default: { // Logical / Class / Package / Object
            auto base = b.addBox("EntidadBase", ObjectType::Class, 240, 60, 190, 110);
            if (base) {
                b.addAttr(base, "id", "int");
                repo.SaveElement(*base);
            }
            auto child = b.addBox("EntidadConcreta", ObjectType::Class, 240, 240, 190, 110);
            if (child) {
                b.addAttr(child, "nombre", "std::string");
                b.addMethod(child, "validar", "bool");
                repo.SaveElement(*child);
            }
            b.connect(child, base, ConnectorType::Generalization);
            break;
        }
    }

    result.ok = true;
    result.packageId = pkg->GetPackageID();
    result.diagramId = diag->GetDiagramID();
    result.elementsCreated = b.elemCount;
    result.connectorsCreated = b.connCount;
    result.diagramsCreated = 1;
    return result;
}

} // namespace ea::editor
