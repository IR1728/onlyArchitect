#include "ea/repository/SqliteStorageEngine.hpp"
#include "ea/model/Package.hpp"
#include "ea/model/Element.hpp"
#include "ea/model/Diagram.hpp"
#include "ea/model/Connector.hpp"
#include "ea/core/Utils.hpp"
#include <iostream>
#include <sstream>
#include <utility>
#include <unordered_set>

namespace ea {

SqliteStorageEngine::SqliteStorageEngine() = default;

SqliteStorageEngine::~SqliteStorageEngine() {
    Close();
}

bool SqliteStorageEngine::Open(const std::string& path) {
    Close();
    sqlite::Database db = sqlite::open_database(path.c_str());
    if (!db) return false;
    // sqlite3_open is lazy: it accepts any file and only fails on the first query
    // ("file is not a database"). Touch the schema now so non-SQLite files are rejected.
    if (sqlite3_exec(db.get(), "SELECT count(*) FROM sqlite_master;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return false; // `db` closes itself
    }
    m_db = std::move(db);
    m_path = path;
    return true;
}

void SqliteStorageEngine::Close() {
    m_db.reset();
    m_path.clear();
    m_package_cache.clear();
    m_element_cache.clear();
    m_diagram_cache.clear();
    m_connector_cache.clear();
}

namespace {

// Column list shared by every query that builds an Element (order matters: see element_from_row)
constexpr const char* kElementColumns =
    "Object_ID, Object_Type, Name, Stereotype, Note, Status, Author, Version, Complexity, GenType, GenFile, "
    "Classifier, ea_guid, IsLeaf, Abstract, ParentID, Package_ID, NType, Alias";

std::string column_text(sqlite3_stmt* stmt, int col, const char* fallback = "") {
    const auto* txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
    return txt ? txt : fallback;
}

std::shared_ptr<Element> element_from_row(sqlite3_stmt* stmt) {
    auto elem = std::make_shared<Element>();
    const std::string typeName = column_text(stmt, 1, "Class");
    const int ntype = sqlite3_column_int(stmt, 17);
    elem->SetElementID(sqlite3_column_int(stmt, 0));
    elem->SetStoredTypeName(typeName);
    elem->SetNType(ntype);
    elem->SetType(object_type_from_ea(typeName, ntype));
    elem->SetName(column_text(stmt, 2));
    elem->SetStereotype(column_text(stmt, 3));
    elem->SetNotes(column_text(stmt, 4));
    elem->SetStatus(column_text(stmt, 5, "Proposed"));
    elem->SetAuthor(column_text(stmt, 6));
    elem->SetVersion(column_text(stmt, 7, "1.0"));
    elem->SetComplexity(column_text(stmt, 8, "1"));
    elem->SetGenType(column_text(stmt, 9, "<none>"));
    elem->SetGenFile(column_text(stmt, 10));
    elem->SetClassifierID(sqlite3_column_int(stmt, 11));
    const std::string guid = column_text(stmt, 12);
    elem->SetElementGUID(guid.empty() ? utils::generate_guid() : guid);
    const std::string abstract = column_text(stmt, 14);
    elem->SetAbstract(abstract == "1" || abstract == "true");
    elem->SetParentID(sqlite3_column_int(stmt, 15));
    elem->SetPackageID(sqlite3_column_int(stmt, 16));
    elem->SetAlias(column_text(stmt, 18));
    return elem;
}

// Column list shared by every query that builds a Connector (order matters: see connector_from_row)
constexpr const char* kConnectorColumns =
    "Connector_ID, Name, Connector_Type, SubType, Stereotype, Start_Object_ID, End_Object_ID, SourceRole, DestRole, "
    "SourceCard, DestCard, Direction, Notes, ea_guid, SeqNo, PtStartY, PtEndY, DiagramID, "
    "PDATA1, PDATA2, PDATA3, PDATA4, PDATA5, SourceIsNavigable, DestIsNavigable";

std::shared_ptr<Connector> connector_from_row(sqlite3_stmt* stmt) {
    auto conn = std::make_shared<Connector>();
    conn->SetConnectorID(sqlite3_column_int(stmt, 0));
    conn->SetName(column_text(stmt, 1));
    conn->SetType(connector_type_from_string(column_text(stmt, 2, "Association")));
    conn->SetSubtype(column_text(stmt, 3));
    conn->SetStereotype(column_text(stmt, 4));
    conn->SetClientID(sqlite3_column_int(stmt, 5));
    conn->SetSupplierID(sqlite3_column_int(stmt, 6));
    conn->SetClientRole(column_text(stmt, 7));
    conn->SetSupplierRole(column_text(stmt, 8));
    conn->SetClientMultiplicity(column_text(stmt, 9));
    conn->SetSupplierMultiplicity(column_text(stmt, 10));
    conn->SetDirection(column_text(stmt, 11, "Source -> Destination"));
    conn->SetNotes(column_text(stmt, 12));
    const std::string guid = column_text(stmt, 13);
    conn->SetConnectorGUID(guid.empty() ? utils::generate_guid() : guid);
    conn->SetSequenceNo(sqlite3_column_int(stmt, 14));
    conn->SetStartY(sqlite3_column_int(stmt, 15));
    conn->SetEndY(sqlite3_column_int(stmt, 16));
    conn->SetDiagramID(sqlite3_column_int(stmt, 17));
    for (int slot = 1; slot <= Connector::PDataSlots; ++slot) conn->SetPData(slot, column_text(stmt, 17 + slot));
    conn->SetSourceNavigable(sqlite3_column_int(stmt, 23) != 0);
    conn->SetDestNavigable(sqlite3_column_int(stmt, 24) != 0);
    return conn;
}

// Object_Type to write: EA's original name when the kind is unchanged, else the name for the kind
std::string stored_type_name(const Element& elem) {
    const auto& original = elem.GetStoredTypeName();
    if (!original.empty() && object_type_from_ea(original, elem.GetNType()) == elem.GetType()) return original;
    return ea_object_type_name(elem.GetType());
}

} // namespace

std::vector<std::shared_ptr<Package>> SqliteStorageEngine::LoadRootPackages() {
    std::vector<std::shared_ptr<Package>> roots;
    if (!m_db) return roots;

    const char* sql = "SELECT Package_ID, Parent_ID, Name, Notes, ea_guid, Version, UMLVersion "
                      "FROM t_package "
                      "WHERE Parent_ID = 0 OR Parent_ID NOT IN (SELECT Package_ID FROM t_package) "
                      "ORDER BY Package_ID ASC;";

    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return roots;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int id = sqlite3_column_int(stmt, 0);
        int parent_id = sqlite3_column_int(stmt, 1);
        const char* name_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        const char* notes_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        const char* guid_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
        const char* ver_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        const char* uml_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));

        auto pkg = std::make_shared<Package>();
        pkg->SetPackageID(id);
        pkg->SetParentID(parent_id);
        pkg->SetName(name_txt ? name_txt : "");
        pkg->SetNotes(notes_txt ? notes_txt : "");
        pkg->SetPackageGUID(guid_txt ? guid_txt : utils::generate_guid());
        pkg->SetVersion(ver_txt ? ver_txt : "1.0");
        pkg->SetUMLVersion(uml_txt ? uml_txt : "2.5");
        pkg->SetIsModel(true);

        m_package_cache[id] = pkg;
        roots.push_back(pkg);
    }

    for (auto& root : roots) {
        LoadPackageChildren(*root);
    }

    return roots;
}

void SqliteStorageEngine::LoadPackageChildren(Package& pkg) {
    if (!m_db) return;
    int pkg_id = pkg.GetPackageID();

    // 1. Sub-packages
    const char* pkg_sql = "SELECT Package_ID, Parent_ID, Name, Notes, ea_guid, Version, UMLVersion "
                          "FROM t_package WHERE Parent_ID = ? ORDER BY Name ASC;";
    if (sqlite::Statement stmt(m_db.get(), pkg_sql); stmt) {
        sqlite3_bind_int(stmt, 1, pkg_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            int id = sqlite3_column_int(stmt, 0);
            int parent_id = sqlite3_column_int(stmt, 1);
            const char* name_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            const char* notes_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            const char* guid_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            const char* ver_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            const char* uml_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));

            auto sub_pkg = std::make_shared<Package>();
            sub_pkg->SetPackageID(id);
            sub_pkg->SetParentID(parent_id);
            sub_pkg->SetName(name_txt ? name_txt : "");
            sub_pkg->SetNotes(notes_txt ? notes_txt : "");
            sub_pkg->SetPackageGUID(guid_txt ? guid_txt : utils::generate_guid());
            sub_pkg->SetVersion(ver_txt ? ver_txt : "1.0");
            sub_pkg->SetUMLVersion(uml_txt ? uml_txt : "2.5");

            m_package_cache[id] = sub_pkg;
            pkg.GetPackages().AddExisting(sub_pkg);
            LoadPackageChildren(*sub_pkg);
        }
    }

    // 2. Elements in this package (top-level elements in package)
    const std::string elem_sql = std::string("SELECT ") + kElementColumns +
                                 " FROM t_object WHERE Package_ID = ? AND (ParentID = 0 OR ParentID IS NULL) "
                                 "ORDER BY Name ASC;";
    if (sqlite::Statement stmt(m_db.get(), elem_sql.c_str()); stmt) {
        sqlite3_bind_int(stmt, 1, pkg_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            auto elem = element_from_row(stmt);
            m_element_cache[elem->GetElementID()] = elem;
            LoadElementDetails(*elem);
            pkg.GetElements().AddExisting(elem);
        }
    }

    // 3. Diagrams in this package
    const char* diag_sql = "SELECT Diagram_ID, Package_ID, ParentID, Diagram_Type, Name, "
                           "Version, Author, Notes, Stereotype, cx, cy, Scale, ea_guid "
                           "FROM t_diagram WHERE Package_ID = ? ORDER BY Name ASC;";
    if (sqlite::Statement stmt(m_db.get(), diag_sql); stmt) {
        sqlite3_bind_int(stmt, 1, pkg_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            int id = sqlite3_column_int(stmt, 0);
            int parent_id = sqlite3_column_int(stmt, 2);
            const char* type_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            const char* name_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            const char* ver_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            const char* auth_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            const char* notes_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            const char* st_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
            int cx = sqlite3_column_int(stmt, 9);
            int cy = sqlite3_column_int(stmt, 10);
            int scale = sqlite3_column_int(stmt, 11);
            const char* guid_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 12));

            auto diag = std::make_shared<Diagram>();
            diag->SetDiagramID(id);
            diag->SetPackageID(pkg_id);
            diag->SetParentID(parent_id);
            diag->SetType(diagram_type_from_string(type_txt ? type_txt : "Logical"));
            diag->SetName(name_txt ? name_txt : "");
            diag->SetVersion(ver_txt ? ver_txt : "1.0");
            diag->SetAuthor(auth_txt ? auth_txt : "");
            diag->SetNotes(notes_txt ? notes_txt : "");
            diag->SetStereotype(st_txt ? st_txt : "");
            diag->SetCx(cx > 0 ? cx : 1000);
            diag->SetCy(cy > 0 ? cy : 800);
            diag->SetScale(scale > 0 ? scale : 100);
            diag->SetDiagramGUID(guid_txt ? guid_txt : utils::generate_guid());

            m_diagram_cache[id] = diag;
            LoadDiagramDetails(*diag);
            pkg.GetDiagrams().AddExisting(diag);
        }
    }
}

void SqliteStorageEngine::LoadElementDetails(Element& elem) {
    if (!m_db) return;
    int elem_id = elem.GetElementID();

    // Attributes
    const char* attr_sql = "SELECT ID, Object_ID, Name, Scope, Type, [Default], Notes, Pos, ea_guid, "
                           "IsStatic, Const, LowerBound, UpperBound "
                           "FROM t_attribute WHERE Object_ID = ? ORDER BY Pos ASC;";
    if (sqlite::Statement stmt(m_db.get(), attr_sql); stmt) {
        sqlite3_bind_int(stmt, 1, elem_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            auto attr = std::make_shared<Attribute>();
            attr->SetAttributeID(sqlite3_column_int(stmt, 0));
            attr->SetObjectID(elem_id);
            const char* n = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            const char* s = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            const char* t = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            const char* d = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            const char* no = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            int p = sqlite3_column_int(stmt, 7);
            const char* g = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));

            attr->SetName(n ? n : "");
            attr->SetVisibility(scope_from_string(s ? s : "Public"));
            attr->SetType(t ? t : "");
            attr->SetDefault(d ? d : "");
            attr->SetNotes(no ? no : "");
            attr->SetPos(p);
            attr->SetAttributeGUID(g ? g : utils::generate_guid());
            attr->SetStatic(sqlite3_column_int(stmt, 9) != 0);
            attr->SetConst(sqlite3_column_int(stmt, 10) != 0);
            attr->SetLowerBound(column_text(stmt, 11, "1"));
            attr->SetUpperBound(column_text(stmt, 12, "1"));
            elem.GetAttributes().AddExisting(attr);
        }
    }

    // Operations / Methods
    const char* op_sql = "SELECT OperationID, Object_ID, Name, Scope, Type, Notes, Pos, ea_guid, "
                         "IsStatic, Abstract, Const "
                         "FROM t_operation WHERE Object_ID = ? ORDER BY Pos ASC;";
    // Compiled once and re-run per operation (sqlite3_reset) instead of re-prepared in the loop
    const char* param_sql = "SELECT Name, Type, [Default], Kind, Pos "
                            "FROM t_operationparams WHERE OperationID = ? ORDER BY Pos ASC;";
    const sqlite::Statement param_stmt(m_db.get(), param_sql);
    if (sqlite::Statement stmt(m_db.get(), op_sql); stmt) {
        sqlite3_bind_int(stmt, 1, elem_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            auto meth = std::make_shared<Method>();
            int op_id = sqlite3_column_int(stmt, 0);
            meth->SetMethodID(op_id);
            meth->SetObjectID(elem_id);
            const char* n = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            const char* s = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            const char* t = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            const char* no = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            int p = sqlite3_column_int(stmt, 6);
            const char* g = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));

            meth->SetName(n ? n : "");
            meth->SetVisibility(scope_from_string(s ? s : "Public"));
            meth->SetReturnType(t ? t : "void");
            meth->SetNotes(no ? no : "");
            meth->SetPos(p);
            meth->SetMethodGUID(g ? g : utils::generate_guid());
            meth->SetStatic(sqlite3_column_int(stmt, 8) != 0);
            const std::string abstract = column_text(stmt, 9);
            meth->SetAbstract(abstract == "1" || abstract == "true");
            meth->SetConst(sqlite3_column_int(stmt, 10) != 0);

            // Load parameters for operation
            if (param_stmt) {
                sqlite3_reset(param_stmt);
                sqlite3_bind_int(param_stmt, 1, op_id);
                while (sqlite3_step(param_stmt) == SQLITE_ROW) {
                    Parameter param;
                    const char* pn = reinterpret_cast<const char*>(sqlite3_column_text(param_stmt, 0));
                    const char* pt = reinterpret_cast<const char*>(sqlite3_column_text(param_stmt, 1));
                    const char* pd = reinterpret_cast<const char*>(sqlite3_column_text(param_stmt, 2));
                    const char* pk = reinterpret_cast<const char*>(sqlite3_column_text(param_stmt, 3));
                    param.name = pn ? pn : "";
                    param.type = pt ? pt : "";
                    param.default_value = pd ? pd : "";
                    param.kind = pk ? pk : "in";
                    param.pos = sqlite3_column_int(param_stmt, 4);
                    meth->AddParameter(std::move(param));
                }
            }

            elem.GetMethods().AddExisting(meth);
        }
    }

    // Connectors connected to this element
    const std::string conn_sql = std::string("SELECT ") + kConnectorColumns +
                                 " FROM t_connector WHERE Start_Object_ID = ? OR End_Object_ID = ?;";
    if (sqlite::Statement stmt(m_db.get(), conn_sql.c_str()); stmt) {
        sqlite3_bind_int(stmt, 1, elem_id);
        sqlite3_bind_int(stmt, 2, elem_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const int c_id = sqlite3_column_int(stmt, 0);
            auto it = m_connector_cache.find(c_id);
            if (it != m_connector_cache.end()) {
                elem.GetConnectors().AddExisting(it->second);
                continue;
            }
            auto conn = connector_from_row(stmt);
            m_connector_cache[c_id] = conn;
            elem.GetConnectors().AddExisting(conn);
        }
    }
}

void SqliteStorageEngine::LoadDiagramDetails(Diagram& diag) {
    if (!m_db) return;
    int diag_id = diag.GetDiagramID();

    // Diagram objects
    const char* obj_sql = "SELECT Diagram_ID, Object_ID, RectLeft, RectTop, RectRight, RectBottom, "
                          "Sequence, ObjectStyle, Instance_ID "
                          "FROM t_diagramobjects WHERE Diagram_ID = ? ORDER BY Sequence ASC;";
    if (sqlite::Statement stmt(m_db.get(), obj_sql); stmt) {
        sqlite3_bind_int(stmt, 1, diag_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            int d_id = sqlite3_column_int(stmt, 0);
            int o_id = sqlite3_column_int(stmt, 1);
            int left = sqlite3_column_int(stmt, 2);
            int top = sqlite3_column_int(stmt, 3);
            int right = sqlite3_column_int(stmt, 4);
            int bottom = sqlite3_column_int(stmt, 5);
            int seq = sqlite3_column_int(stmt, 6);
            const char* style = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            int inst_id = sqlite3_column_int(stmt, 8);

            auto dobj = std::make_shared<DiagramObject>(d_id, o_id, left, top, right, bottom, seq);
            dobj->SetStyle(style ? style : "");
            dobj->SetInstanceID(inst_id);
            diag.GetDiagramObjects().AddExisting(dobj);
        }
    }

    // Diagram links
    std::unordered_set<int> known_connector_ids;
    const char* link_sql = "SELECT DiagramID, ConnectorID, Geometry, Style, Hidden, Path, Instance_ID "
                           "FROM t_diagramlinks WHERE DiagramID = ?;";
    if (sqlite::Statement stmt(m_db.get(), link_sql); stmt) {
        sqlite3_bind_int(stmt, 1, diag_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            int d_id = sqlite3_column_int(stmt, 0);
            int c_id = sqlite3_column_int(stmt, 1);
            const char* geom = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            const char* style = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            int hidden = sqlite3_column_int(stmt, 4);
            const char* path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            int inst_id = sqlite3_column_int(stmt, 6);

            auto dlink = std::make_shared<DiagramLink>(d_id, c_id);
            dlink->SetGeometry(geom ? geom : "");
            dlink->SetStyle(style ? style : "");
            dlink->SetHidden(hidden != 0);
            dlink->SetPath(path ? path : "");
            dlink->SetInstanceID(inst_id);
            diag.GetDiagramLinks().AddExisting(dlink);
            known_connector_ids.insert(c_id);
        }
    }

    // Discover implicit connectors between diagram objects (EA convention: connectors between visible objects belong to diagram unless explicitly hidden)
    std::string obj_ids_str;
    for (size_t i = 0; i < diag.GetDiagramObjects().size(); ++i) {
        const auto& obj = diag.GetDiagramObjects()[i];
        if (obj) {
            if (!obj_ids_str.empty()) obj_ids_str += ",";
            obj_ids_str += std::to_string(obj->GetElementID());
        }
    }

    if (!obj_ids_str.empty()) {
        std::string implicit_sql = "SELECT Connector_ID FROM t_connector "
                                   "WHERE Start_Object_ID IN (" + obj_ids_str + ") "
                                   "AND End_Object_ID IN (" + obj_ids_str + ");";
        if (sqlite::Statement imp_stmt(m_db.get(), implicit_sql.c_str()); imp_stmt) {
            while (sqlite3_step(imp_stmt) == SQLITE_ROW) {
                int c_id = sqlite3_column_int(imp_stmt, 0);
                if (known_connector_ids.find(c_id) == known_connector_ids.end()) {
                    auto dlink = std::make_shared<DiagramLink>(diag_id, c_id);
                    dlink->SetHidden(false);
                    diag.GetDiagramLinks().AddExisting(dlink);
                    known_connector_ids.insert(c_id);
                }
            }
        }
    }
}

std::shared_ptr<Package> SqliteStorageEngine::LoadPackage(int package_id) {
    auto it = m_package_cache.find(package_id);
    if (it != m_package_cache.end()) return it->second;

    const char* sql = "SELECT Package_ID, Parent_ID, Name, Notes, ea_guid, Version, UMLVersion "
                      "FROM t_package WHERE Package_ID = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_int(stmt, 1, package_id);

    std::shared_ptr<Package> pkg = nullptr;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        pkg = std::make_shared<Package>();
        pkg->SetPackageID(sqlite3_column_int(stmt, 0));
        pkg->SetParentID(sqlite3_column_int(stmt, 1));
        const char* n = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        const char* no = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        const char* g = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
        const char* v = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        const char* u = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));

        pkg->SetName(n ? n : "");
        pkg->SetNotes(no ? no : "");
        pkg->SetPackageGUID(g ? g : utils::generate_guid());
        pkg->SetVersion(v ? v : "1.0");
        pkg->SetUMLVersion(u ? u : "2.5");
        m_package_cache[package_id] = pkg;
    }

    if (pkg) {
        LoadPackageChildren(*pkg);
    }
    return pkg;
}

std::shared_ptr<Package> SqliteStorageEngine::LoadPackageByGuid(const Guid& guid) {
    const char* sql = "SELECT Package_ID FROM t_package WHERE ea_guid = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_text(stmt, 1, guid.c_str(), -1, SQLITE_STATIC);
    int id = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = sqlite3_column_int(stmt, 0);
    }
    return id ? LoadPackage(id) : nullptr;
}

std::shared_ptr<Element> SqliteStorageEngine::LoadElement(int element_id) {
    auto it = m_element_cache.find(element_id);
    if (it != m_element_cache.end()) return it->second;

    const std::string sql = std::string("SELECT ") + kElementColumns + " FROM t_object WHERE Object_ID = ?;";
    sqlite::Statement stmt(m_db.get(), sql.c_str());
    if (!stmt) return nullptr;
    sqlite3_bind_int(stmt, 1, element_id);

    std::shared_ptr<Element> elem = nullptr;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        elem = element_from_row(stmt);
        m_element_cache[element_id] = elem;
    }

    if (elem) {
        LoadElementDetails(*elem);
    }
    return elem;
}

std::shared_ptr<Element> SqliteStorageEngine::LoadElementByGuid(const Guid& guid) {
    const char* sql = "SELECT Object_ID FROM t_object WHERE ea_guid = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_text(stmt, 1, guid.c_str(), -1, SQLITE_STATIC);
    int id = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = sqlite3_column_int(stmt, 0);
    }
    return id ? LoadElement(id) : nullptr;
}

std::shared_ptr<Diagram> SqliteStorageEngine::LoadDiagram(int diagram_id) {
    auto it = m_diagram_cache.find(diagram_id);
    if (it != m_diagram_cache.end()) return it->second;

    const char* sql = "SELECT Diagram_ID, Package_ID, ParentID, Diagram_Type, Name, "
                      "Version, Author, Notes, Stereotype, cx, cy, Scale, ea_guid "
                      "FROM t_diagram WHERE Diagram_ID = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_int(stmt, 1, diagram_id);

    std::shared_ptr<Diagram> diag = nullptr;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        diag = std::make_shared<Diagram>();
        diag->SetDiagramID(sqlite3_column_int(stmt, 0));
        diag->SetPackageID(sqlite3_column_int(stmt, 1));
        diag->SetParentID(sqlite3_column_int(stmt, 2));
        const char* type_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        const char* name_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
        const char* ver_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        const char* auth_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
        const char* notes_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
        const char* st_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
        int cx = sqlite3_column_int(stmt, 9);
        int cy = sqlite3_column_int(stmt, 10);
        int scale = sqlite3_column_int(stmt, 11);
        const char* guid_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 12));

        diag->SetType(diagram_type_from_string(type_txt ? type_txt : "Logical"));
        diag->SetName(name_txt ? name_txt : "");
        diag->SetVersion(ver_txt ? ver_txt : "1.0");
        diag->SetAuthor(auth_txt ? auth_txt : "");
        diag->SetNotes(notes_txt ? notes_txt : "");
        diag->SetStereotype(st_txt ? st_txt : "");
        diag->SetCx(cx > 0 ? cx : 1000);
        diag->SetCy(cy > 0 ? cy : 800);
        diag->SetScale(scale > 0 ? scale : 100);
        diag->SetDiagramGUID(guid_txt ? guid_txt : utils::generate_guid());

        m_diagram_cache[diagram_id] = diag;
    }

    if (diag) {
        LoadDiagramDetails(*diag);
    }
    return diag;
}

std::shared_ptr<Diagram> SqliteStorageEngine::LoadDiagramByGuid(const Guid& guid) {
    const char* sql = "SELECT Diagram_ID FROM t_diagram WHERE ea_guid = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_text(stmt, 1, guid.c_str(), -1, SQLITE_STATIC);
    int id = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = sqlite3_column_int(stmt, 0);
    }
    return id ? LoadDiagram(id) : nullptr;
}

std::shared_ptr<Connector> SqliteStorageEngine::LoadConnector(int connector_id) {
    auto it = m_connector_cache.find(connector_id);
    if (it != m_connector_cache.end()) return it->second;

    const std::string sql = std::string("SELECT ") + kConnectorColumns + " FROM t_connector WHERE Connector_ID = ?;";
    sqlite::Statement stmt(m_db.get(), sql.c_str());
    if (!stmt) return nullptr;
    sqlite3_bind_int(stmt, 1, connector_id);

    std::shared_ptr<Connector> conn = nullptr;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        conn = connector_from_row(stmt);
        m_connector_cache[connector_id] = conn;
    }
    return conn;
}

std::shared_ptr<Connector> SqliteStorageEngine::LoadConnectorByGuid(const Guid& guid) {
    const char* sql = "SELECT Connector_ID FROM t_connector WHERE ea_guid = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return nullptr;
    sqlite3_bind_text(stmt, 1, guid.c_str(), -1, SQLITE_STATIC);
    int id = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = sqlite3_column_int(stmt, 0);
    }
    return id ? LoadConnector(id) : nullptr;
}

namespace {

int next_table_id(sqlite3* db, const char* table, const char* idCol) {
    const std::string sql = std::string("SELECT COALESCE(MAX(") + idCol + "), 0) + 1 FROM " + table + ";";
    sqlite::Statement stmt(db, sql.c_str());
    if (stmt && sqlite3_step(stmt) == SQLITE_ROW) {
        return sqlite3_column_int(stmt, 0);
    }
    return 1;
}

bool table_exists(sqlite3* db, const char* table) {
    sqlite::Statement stmt(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND lower(name)=lower(?) LIMIT 1;");
    if (!stmt) return false;
    sqlite3_bind_text(stmt, 1, table, -1, SQLITE_STATIC);
    return sqlite3_step(stmt) == SQLITE_ROW;
}

void log_sql_err(sqlite3* db, const char* where) {
    std::cerr << "onlyArchitect SQLite error in " << where << ": "
              << (db ? sqlite3_errmsg(db) : "null db") << std::endl;
}

} // namespace

bool SqliteStorageEngine::SavePackage(Package& pkg) {
    if (!m_db) return false;
    if (pkg.GetPackageID() <= 0) {
        pkg.SetPackageID(next_table_id(m_db.get(), "t_package", "Package_ID"));
    }
    if (pkg.GetPackageGUID().empty()) {
        pkg.SetPackageGUID(utils::generate_guid());
    }

    // Update-first, then insert if absent: works on every .qea schema even when
    // mdbtools/EA tables lack PRIMARY KEY or UNIQUE constraints for ON CONFLICT.
    const char* update_sql = "UPDATE t_package SET Parent_ID=?, Name=?, Notes=?, Version=?, UMLVersion=? "
                             "WHERE Package_ID=?;";
    {
        sqlite::Statement stmt(m_db.get(), update_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SavePackage(UPDATE prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, pkg.GetParentID());
        sqlite3_bind_text(stmt, 2, pkg.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, pkg.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 4, pkg.GetVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 5, pkg.GetUMLVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 6, pkg.GetPackageID());
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SavePackage(UPDATE step)");
            return false;
        }
        if (sqlite3_changes(m_db.get()) > 0) return true;
    }

    const char* insert_sql = "INSERT INTO t_package (Package_ID, Parent_ID, Name, Notes, ea_guid, Version, UMLVersion, "
                             "IsControlled, Protected, UseDTD, LogXML) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?, 0, 0, 0, 0);";
    sqlite::Statement stmt(m_db.get(), insert_sql);
    if (!stmt) { log_sql_err(m_db.get(), "SavePackage(INSERT prepare)"); return false; }
    sqlite3_bind_int(stmt, 1, pkg.GetPackageID());
    sqlite3_bind_int(stmt, 2, pkg.GetParentID());
    sqlite3_bind_text(stmt, 3, pkg.GetName().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, pkg.GetNotes().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, pkg.GetPackageGUID().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 6, pkg.GetVersion().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, pkg.GetUMLVersion().c_str(), -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        log_sql_err(m_db.get(), "SavePackage(INSERT step)");
        return false;
    }
    return true;
}

bool SqliteStorageEngine::SaveElement(Element& elem) {
    if (!m_db) return false;
    if (elem.GetElementID() <= 0) {
        elem.SetElementID(next_table_id(m_db.get(), "t_object", "Object_ID"));
    }
    if (elem.GetElementGUID().empty()) {
        elem.SetElementGUID(utils::generate_guid());
    }

    const std::string typeName = stored_type_name(elem);
    const char* update_sql = "UPDATE t_object SET "
                             "Package_ID=?, ParentID=?, Object_Type=?, NType=?, Alias=?, "
                             "Name=?, Stereotype=?, Note=?, Status=?, Author=?, Version=?, "
                             "Complexity=?, GenType=?, GenFile=?, Classifier=?, Abstract=? "
                             "WHERE Object_ID=?;";
    bool updated = false;
    {
        sqlite::Statement stmt(m_db.get(), update_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveElement(UPDATE prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, elem.GetPackageID());
        sqlite3_bind_int(stmt, 2, elem.GetParentID());
        sqlite3_bind_text(stmt, 3, typeName.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 4, elem.GetNType());
        sqlite3_bind_text(stmt, 5, elem.GetAlias().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 6, elem.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 7, elem.GetStereotype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 8, elem.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 9, elem.GetStatus().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 10, elem.GetAuthor().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 11, elem.GetVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 12, elem.GetComplexity().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 13, elem.GetGenType().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 14, elem.GetGenFile().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 15, elem.GetClassifierID());
        sqlite3_bind_text(stmt, 16, elem.IsAbstract() ? "1" : "0", -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 17, elem.GetElementID());
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SaveElement(UPDATE step)");
            return false;
        }
        updated = (sqlite3_changes(m_db.get()) > 0);
    }

    if (!updated) {
        const char* insert_sql = "INSERT INTO t_object (Object_ID, Package_ID, ParentID, Object_Type, Name, "
                                 "Stereotype, Note, Status, Author, Version, Complexity, GenType, GenFile, "
                                 "Classifier, ea_guid, Abstract, NType, Alias, IsRoot, IsLeaf, IsSpec, IsActive) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, 0, 0, 0);";
        sqlite::Statement stmt(m_db.get(), insert_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveElement(INSERT prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, elem.GetElementID());
        sqlite3_bind_int(stmt, 2, elem.GetPackageID());
        sqlite3_bind_int(stmt, 3, elem.GetParentID());
        sqlite3_bind_text(stmt, 4, typeName.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, elem.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 6, elem.GetStereotype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 7, elem.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 8, elem.GetStatus().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 9, elem.GetAuthor().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 10, elem.GetVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 11, elem.GetComplexity().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 12, elem.GetGenType().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 13, elem.GetGenFile().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 14, elem.GetClassifierID());
        sqlite3_bind_text(stmt, 15, elem.GetElementGUID().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 16, elem.IsAbstract() ? "1" : "0", -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 17, elem.GetNType());
        sqlite3_bind_text(stmt, 18, elem.GetAlias().c_str(), -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SaveElement(INSERT step)");
            return false;
        }
    }

    return SaveFeatures(elem);
}

// Attributes, operations and parameters of `elem` become exactly what the model holds. Rows are
// updated in place (EA columns we do not model, such as IsCollection or Style, are preserved),
// new ones inserted and removed ones deleted, all-or-nothing.
bool SqliteStorageEngine::SaveFeatures(Element& elem) {
    if (!Execute("SAVEPOINT save_features;")) return false;
    const bool ok = SaveAttributes(elem) && SaveOperations(elem);
    if (!ok) Execute("ROLLBACK TO save_features;");
    return Execute("RELEASE save_features;") && ok;
}

namespace {

// Ids stored for `ownerId` in `table` that are not in `kept`
std::vector<int> stale_ids(sqlite3* db, const char* table, const char* idColumn, int ownerId,
                           const std::unordered_set<int>& kept) {
    std::vector<int> out;
    const std::string sql = std::string("SELECT ") + idColumn + " FROM " + table + " WHERE Object_ID = ?;";
    sqlite::Statement stmt(db, sql.c_str());
    if (!stmt) return out;
    sqlite3_bind_int(stmt, 1, ownerId);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const int id = sqlite3_column_int(stmt, 0);
        if (!kept.count(id)) out.push_back(id);
    }
    return out;
}

bool run_with_id(sqlite3* db, const char* sql, int id) {
    sqlite::Statement stmt(db, sql);
    if (!stmt) return false;
    sqlite3_bind_int(stmt, 1, id);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    return ok;
}

} // namespace

bool SqliteStorageEngine::SaveAttributes(Element& elem) {
    const char* update_sql = "UPDATE t_attribute SET Object_ID=?, Name=?, Scope=?, Type=?, [Default]=?, Notes=?, "
                             "Pos=?, IsStatic=?, Const=?, LowerBound=?, UpperBound=? WHERE ID=?;";
    const char* insert_sql = "INSERT INTO t_attribute (ID, Object_ID, Name, Scope, Type, [Default], Notes, Pos, ea_guid, "
                             "IsStatic, Const, LowerBound, UpperBound) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite::Statement upd(m_db.get(), update_sql);
    sqlite::Statement ins(m_db.get(), insert_sql);
    if (!upd || !ins) { log_sql_err(m_db.get(), "SaveAttributes(prepare)"); return false; }

    std::unordered_set<int> kept;
    kept.reserve(elem.GetAttributes().size());
    int pos = 0;
    bool ok = true;
    for (const auto& attr : elem.GetAttributes()) {
        if (!attr) continue;
        if (attr->GetAttributeGUID().empty()) attr->SetAttributeGUID(utils::generate_guid());
        attr->SetObjectID(elem.GetElementID());
        attr->SetPos(pos++);
        const std::string scope = to_string(attr->GetVisibility());

        bool updated = false;
        if (attr->GetAttributeID() > 0) {
            sqlite3_reset(upd);
            sqlite3_bind_int(upd, 1, elem.GetElementID());
            sqlite3_bind_text(upd, 2, attr->GetName().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 3, scope.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(upd, 4, attr->GetType().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 5, attr->GetDefault().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 6, attr->GetNotes().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 7, attr->GetPos());
            sqlite3_bind_int(upd, 8, attr->IsStatic() ? 1 : 0);
            sqlite3_bind_int(upd, 9, attr->IsConst() ? 1 : 0);
            sqlite3_bind_text(upd, 10, attr->GetLowerBound().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 11, attr->GetUpperBound().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 12, attr->GetAttributeID());
            if (sqlite3_step(upd) != SQLITE_DONE) { log_sql_err(m_db.get(), "SaveAttributes(UPDATE)"); ok = false; break; }
            updated = (sqlite3_changes(m_db.get()) > 0);
        } else {
            attr->SetAttributeID(next_table_id(m_db.get(), "t_attribute", "ID"));
        }

        if (!updated) {
            sqlite3_reset(ins);
            sqlite3_bind_int(ins, 1, attr->GetAttributeID());
            sqlite3_bind_int(ins, 2, elem.GetElementID());
            sqlite3_bind_text(ins, 3, attr->GetName().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 4, scope.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(ins, 5, attr->GetType().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 6, attr->GetDefault().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 7, attr->GetNotes().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(ins, 8, attr->GetPos());
            sqlite3_bind_text(ins, 9, attr->GetAttributeGUID().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(ins, 10, attr->IsStatic() ? 1 : 0);
            sqlite3_bind_int(ins, 11, attr->IsConst() ? 1 : 0);
            sqlite3_bind_text(ins, 12, attr->GetLowerBound().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 13, attr->GetUpperBound().c_str(), -1, SQLITE_STATIC);
            if (sqlite3_step(ins) != SQLITE_DONE) { log_sql_err(m_db.get(), "SaveAttributes(INSERT)"); ok = false; break; }
        }
        kept.insert(attr->GetAttributeID());
    }
    if (!ok) return false;
    const bool hasAttrTag = table_exists(m_db.get(), "t_attributetag");
    const bool hasAttrCons = table_exists(m_db.get(), "t_attributeconstraints");
    for (int id : stale_ids(m_db.get(), "t_attribute", "ID", elem.GetElementID(), kept)) {
        if (hasAttrTag && !run_with_id(m_db.get(), "DELETE FROM t_attributetag WHERE ElementID = ?;", id)) return false;
        if (hasAttrCons && !run_with_id(m_db.get(), "DELETE FROM t_attributeconstraints WHERE Object_ID = (SELECT Object_ID FROM "
                               "t_attribute WHERE ID = ?1) AND AttName = (SELECT Name FROM t_attribute WHERE ID = ?1);", id)) return false;
        if (!run_with_id(m_db.get(), "DELETE FROM t_attribute WHERE ID = ?;", id)) return false;
    }
    return true;
}

bool SqliteStorageEngine::SaveOperations(Element& elem) {
    const char* update_sql = "UPDATE t_operation SET Object_ID=?, Name=?, Scope=?, Type=?, Notes=?, Pos=?, "
                             "IsStatic=?, Abstract=?, Const=? WHERE OperationID=?;";
    const char* insert_sql = "INSERT INTO t_operation (OperationID, Object_ID, Name, Scope, Type, Notes, Pos, ea_guid, "
                             "IsStatic, Abstract, Const, Pure, IsRoot, IsLeaf, IsQuery) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, 0, 0, 0);";
    const char* param_sql = "INSERT INTO t_operationparams (OperationID, Name, Type, [Default], Kind, Pos, ea_guid) "
                            "VALUES (?, ?, ?, ?, ?, ?, ?);";
    sqlite::Statement upd(m_db.get(), update_sql);
    sqlite::Statement ins(m_db.get(), insert_sql);
    sqlite::Statement param(m_db.get(), param_sql);
    if (!upd || !ins || !param) { log_sql_err(m_db.get(), "SaveOperations(prepare)"); return false; }

    std::unordered_set<int> kept;
    kept.reserve(elem.GetMethods().size());
    int pos = 0;
    bool ok = true;
    for (const auto& meth : elem.GetMethods()) {
        if (!meth) continue;
        if (meth->GetMethodGUID().empty()) meth->SetMethodGUID(utils::generate_guid());
        meth->SetObjectID(elem.GetElementID());
        meth->SetPos(pos++);
        const std::string scope = to_string(meth->GetVisibility());

        bool updated = false;
        if (meth->GetMethodID() > 0) {
            sqlite3_reset(upd);
            sqlite3_bind_int(upd, 1, elem.GetElementID());
            sqlite3_bind_text(upd, 2, meth->GetName().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 3, scope.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(upd, 4, meth->GetReturnType().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(upd, 5, meth->GetNotes().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 6, meth->GetPos());
            sqlite3_bind_int(upd, 7, meth->IsStatic() ? 1 : 0);
            sqlite3_bind_text(upd, 8, meth->IsAbstract() ? "1" : "0", -1, SQLITE_STATIC);
            sqlite3_bind_int(upd, 9, meth->IsConst() ? 1 : 0);
            sqlite3_bind_int(upd, 10, meth->GetMethodID());
            if (sqlite3_step(upd) != SQLITE_DONE) { log_sql_err(m_db.get(), "SaveOperations(UPDATE)"); ok = false; break; }
            updated = (sqlite3_changes(m_db.get()) > 0);
        } else {
            meth->SetMethodID(next_table_id(m_db.get(), "t_operation", "OperationID"));
        }

        if (!updated) {
            sqlite3_reset(ins);
            sqlite3_bind_int(ins, 1, meth->GetMethodID());
            sqlite3_bind_int(ins, 2, elem.GetElementID());
            sqlite3_bind_text(ins, 3, meth->GetName().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 4, scope.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(ins, 5, meth->GetReturnType().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(ins, 6, meth->GetNotes().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(ins, 7, meth->GetPos());
            sqlite3_bind_text(ins, 8, meth->GetMethodGUID().c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(ins, 9, meth->IsStatic() ? 1 : 0);
            sqlite3_bind_text(ins, 10, meth->IsAbstract() ? "1" : "0", -1, SQLITE_STATIC);
            sqlite3_bind_int(ins, 11, meth->IsConst() ? 1 : 0);
            if (sqlite3_step(ins) != SQLITE_DONE) { log_sql_err(m_db.get(), "SaveOperations(INSERT)"); ok = false; break; }
        }
        kept.insert(meth->GetMethodID());

        // Parameters: the list is small and ordered, rewrite it
        if (!run_with_id(m_db.get(), "DELETE FROM t_operationparams WHERE OperationID = ?;", meth->GetMethodID())) {
            ok = false;
            break;
        }
        int ppos = 0;
        for (const auto& p : meth->GetParameters()) {
            sqlite3_reset(param);
            sqlite3_bind_int(param, 1, meth->GetMethodID());
            sqlite3_bind_text(param, 2, p.name.c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(param, 3, p.type.c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(param, 4, p.default_value.c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_text(param, 5, p.kind.c_str(), -1, SQLITE_STATIC);
            sqlite3_bind_int(param, 6, ppos++);
            const std::string guid = utils::generate_guid();
            sqlite3_bind_text(param, 7, guid.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(param) != SQLITE_DONE) { log_sql_err(m_db.get(), "SaveOperations(param INSERT)"); ok = false; break; }
        }
        if (!ok) break;
    }
    if (!ok) return false;
    const bool hasOpTag = table_exists(m_db.get(), "t_operationtag");
    const bool hasOpPre = table_exists(m_db.get(), "t_operationpres");
    const bool hasOpPost = table_exists(m_db.get(), "t_operationposts");
    for (int id : stale_ids(m_db.get(), "t_operation", "OperationID", elem.GetElementID(), kept)) {
        if (!run_with_id(m_db.get(), "DELETE FROM t_operationparams WHERE OperationID = ?;", id)) return false;
        if (hasOpTag && !run_with_id(m_db.get(), "DELETE FROM t_operationtag WHERE ElementID = ?;", id)) return false;
        if (hasOpPre && !run_with_id(m_db.get(), "DELETE FROM t_operationpres WHERE OperationID = ?;", id)) return false;
        if (hasOpPost && !run_with_id(m_db.get(), "DELETE FROM t_operationposts WHERE OperationID = ?;", id)) return false;
        if (!run_with_id(m_db.get(), "DELETE FROM t_operation WHERE OperationID = ?;", id)) return false;
    }
    return true;
}

bool SqliteStorageEngine::SaveConnector(Connector& conn) {
    if (!m_db) return false;
    if (conn.GetConnectorID() <= 0) {
        conn.SetConnectorID(next_table_id(m_db.get(), "t_connector", "Connector_ID"));
    }
    if (conn.GetConnectorGUID().empty()) {
        conn.SetConnectorGUID(utils::generate_guid());
    }

    const std::string typeStr = to_string(conn.GetType());
    const char* update_sql = "UPDATE t_connector SET "
                             "Name=?, Connector_Type=?, SubType=?, Stereotype=?, "
                             "Start_Object_ID=?, End_Object_ID=?, SourceRole=?, DestRole=?, "
                             "SourceCard=?, DestCard=?, Direction=?, Notes=?, SeqNo=?, "
                             "PtStartY=?, PtEndY=?, DiagramID=?, PDATA1=?, PDATA2=?, PDATA3=?, PDATA4=?, PDATA5=?, "
                             "SourceIsNavigable=?, DestIsNavigable=? "
                             "WHERE Connector_ID=?;";
    {
        sqlite::Statement stmt(m_db.get(), update_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveConnector(UPDATE prepare)"); return false; }
        sqlite3_bind_text(stmt, 1, conn.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, typeStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, conn.GetSubtype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 4, conn.GetStereotype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 5, conn.GetClientID());
        sqlite3_bind_int(stmt, 6, conn.GetSupplierID());
        sqlite3_bind_text(stmt, 7, conn.GetClientRole().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 8, conn.GetSupplierRole().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 9, conn.GetClientMultiplicity().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 10, conn.GetSupplierMultiplicity().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 11, conn.GetDirection().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 12, conn.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 13, conn.GetSequenceNo());
        sqlite3_bind_int(stmt, 14, conn.GetStartY());
        sqlite3_bind_int(stmt, 15, conn.GetEndY());
        sqlite3_bind_int(stmt, 16, conn.GetDiagramID());
        for (int slot = 1; slot <= Connector::PDataSlots; ++slot) {
            const auto& v = conn.GetPData(slot);
            if (v.empty()) sqlite3_bind_null(stmt, 16 + slot);
            else sqlite3_bind_text(stmt, 16 + slot, v.c_str(), -1, SQLITE_STATIC);
        }
        sqlite3_bind_int(stmt, 22, conn.IsSourceNavigable() ? 1 : 0);
        sqlite3_bind_int(stmt, 23, conn.IsDestNavigable() ? 1 : 0);
        sqlite3_bind_int(stmt, 24, conn.GetConnectorID());
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SaveConnector(UPDATE step)");
            return false;
        }
        if (sqlite3_changes(m_db.get()) > 0) return true;
    }

    const char* insert_sql = "INSERT INTO t_connector (Connector_ID, Name, Connector_Type, SubType, Stereotype, "
                             "Start_Object_ID, End_Object_ID, SourceRole, DestRole, SourceCard, DestCard, "
                             "Direction, Notes, ea_guid, SeqNo, PtStartY, PtEndY, DiagramID, PDATA1, PDATA2, PDATA3, PDATA4, PDATA5, "
                             "SourceIsNavigable, DestIsNavigable, IsRoot, IsLeaf, IsSpec, IsSignal, IsStimulus) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, 0, 0, 0, 0);";
    sqlite::Statement stmt(m_db.get(), insert_sql);
    if (!stmt) { log_sql_err(m_db.get(), "SaveConnector(INSERT prepare)"); return false; }

    sqlite3_bind_int(stmt, 1, conn.GetConnectorID());
    sqlite3_bind_text(stmt, 2, conn.GetName().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, typeStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, conn.GetSubtype().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, conn.GetStereotype().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 6, conn.GetClientID());
    sqlite3_bind_int(stmt, 7, conn.GetSupplierID());
    sqlite3_bind_text(stmt, 8, conn.GetClientRole().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 9, conn.GetSupplierRole().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 10, conn.GetClientMultiplicity().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 11, conn.GetSupplierMultiplicity().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 12, conn.GetDirection().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 13, conn.GetNotes().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 14, conn.GetConnectorGUID().c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 15, conn.GetSequenceNo());
    sqlite3_bind_int(stmt, 16, conn.GetStartY());
    sqlite3_bind_int(stmt, 17, conn.GetEndY());
    sqlite3_bind_int(stmt, 18, conn.GetDiagramID());
    for (int slot = 1; slot <= Connector::PDataSlots; ++slot) {
        const auto& v = conn.GetPData(slot);
        if (v.empty()) sqlite3_bind_null(stmt, 18 + slot); // EA leaves unused slots NULL
        else sqlite3_bind_text(stmt, 18 + slot, v.c_str(), -1, SQLITE_STATIC);
    }
    sqlite3_bind_int(stmt, 24, conn.IsSourceNavigable() ? 1 : 0);
    sqlite3_bind_int(stmt, 25, conn.IsDestNavigable() ? 1 : 0);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        log_sql_err(m_db.get(), "SaveConnector(INSERT step)");
        return false;
    }
    return true;
}

bool SqliteStorageEngine::SaveDiagram(Diagram& diag) {
    if (!m_db) return false;
    if (diag.GetDiagramID() <= 0) {
        diag.SetDiagramID(next_table_id(m_db.get(), "t_diagram", "Diagram_ID"));
    }
    if (diag.GetDiagramGUID().empty()) {
        diag.SetDiagramGUID(utils::generate_guid());
    }

    const std::string typeStr = to_string(diag.GetType());
    const char* update_sql = "UPDATE t_diagram SET "
                             "Package_ID=?, ParentID=?, Diagram_Type=?, Name=?, Version=?, Author=?, "
                             "Notes=?, Stereotype=?, cx=?, cy=?, Scale=? "
                             "WHERE Diagram_ID=?;";
    bool updated = false;
    {
        sqlite::Statement stmt(m_db.get(), update_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveDiagram(UPDATE prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, diag.GetPackageID());
        sqlite3_bind_int(stmt, 2, diag.GetParentID());
        sqlite3_bind_text(stmt, 3, typeStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, diag.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 5, diag.GetVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 6, diag.GetAuthor().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 7, diag.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 8, diag.GetStereotype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 9, diag.GetCx());
        sqlite3_bind_int(stmt, 10, diag.GetCy());
        sqlite3_bind_int(stmt, 11, diag.GetScale());
        sqlite3_bind_int(stmt, 12, diag.GetDiagramID());
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SaveDiagram(UPDATE step)");
            return false;
        }
        updated = (sqlite3_changes(m_db.get()) > 0);
    }

    if (!updated) {
        const char* insert_sql = "INSERT INTO t_diagram (Diagram_ID, Package_ID, ParentID, Diagram_Type, Name, "
                                 "Version, Author, Notes, Stereotype, cx, cy, Scale, ea_guid, "
                                 "AttPub, AttPri, AttPro, ShowForeign, ShowBorder, ShowPackageContents, Locked) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, 1, 1, 1, 1, 1, 0);";
        sqlite::Statement stmt(m_db.get(), insert_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveDiagram(INSERT prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, diag.GetDiagramID());
        sqlite3_bind_int(stmt, 2, diag.GetPackageID());
        sqlite3_bind_int(stmt, 3, diag.GetParentID());
        sqlite3_bind_text(stmt, 4, typeStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, diag.GetName().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 6, diag.GetVersion().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 7, diag.GetAuthor().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 8, diag.GetNotes().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 9, diag.GetStereotype().c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 10, diag.GetCx());
        sqlite3_bind_int(stmt, 11, diag.GetCy());
        sqlite3_bind_int(stmt, 12, diag.GetScale());
        sqlite3_bind_text(stmt, 13, diag.GetDiagramGUID().c_str(), -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_sql_err(m_db.get(), "SaveDiagram(INSERT step)");
            return false;
        }
    }

    for (size_t i = 0; i < diag.GetDiagramObjects().size(); ++i) {
        const auto& obj = diag.GetDiagramObjects()[i];
        if (obj) {
            SaveDiagramObject(diag.GetDiagramID(), *obj);
        }
    }
    // Bend points of the relationships are part of the layout too (auto-layout rewrites them)
    for (const auto& link : diag.GetDiagramLinks()) {
        if (link && link->GetDiagramID() == diag.GetDiagramID()) SaveDiagramLink(*link);
    }

    return true;
}

bool SqliteStorageEngine::SaveDiagramObject(int diagramId, const DiagramObject& obj) {
    if (!m_db) return false;

    const char* check_sql = "SELECT count(*) FROM t_diagramobjects WHERE Diagram_ID = ? AND Object_ID = ?;";
    int count = 0;
    if (sqlite::Statement check_stmt(m_db.get(), check_sql); check_stmt) {
        sqlite3_bind_int(check_stmt, 1, diagramId);
        sqlite3_bind_int(check_stmt, 2, obj.GetElementID());
        if (sqlite3_step(check_stmt) == SQLITE_ROW) {
            count = sqlite3_column_int(check_stmt, 0);
        }
    }

    sqlite::Statement stmt;
    if (count > 0) {
        const char* update_sql = "UPDATE t_diagramobjects SET "
                                 "RectLeft = ?, RectTop = ?, RectRight = ?, RectBottom = ?, Sequence = ?, ObjectStyle = ? "
                                 "WHERE Diagram_ID = ? AND Object_ID = ?;";
        stmt = sqlite::Statement(m_db.get(), update_sql);
        if (!stmt) return false;
        sqlite3_bind_int(stmt, 1, obj.GetLeft());
        sqlite3_bind_int(stmt, 2, obj.GetTop());
        sqlite3_bind_int(stmt, 3, obj.GetRight());
        sqlite3_bind_int(stmt, 4, obj.GetBottom());
        sqlite3_bind_int(stmt, 5, obj.GetSequence());
        sqlite3_bind_text(stmt, 6, obj.GetStyle().c_str(), -1, SQLITE_STATIC); // colors (BCol/LCol) and EA's keys
        sqlite3_bind_int(stmt, 7, diagramId);
        sqlite3_bind_int(stmt, 8, obj.GetElementID());
    } else {
        const int instId = obj.GetInstanceID() > 0
            ? obj.GetInstanceID()
            : next_table_id(m_db.get(), "t_diagramobjects", "Instance_ID");
        const char* insert_sql = "INSERT INTO t_diagramobjects (Instance_ID, Diagram_ID, Object_ID, RectLeft, RectTop, RectRight, RectBottom, Sequence, ObjectStyle) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);";
        stmt = sqlite::Statement(m_db.get(), insert_sql);
        if (!stmt) { log_sql_err(m_db.get(), "SaveDiagramObject(INSERT prepare)"); return false; }
        sqlite3_bind_int(stmt, 1, instId);
        sqlite3_bind_int(stmt, 2, diagramId);
        sqlite3_bind_int(stmt, 3, obj.GetElementID());
        sqlite3_bind_int(stmt, 4, obj.GetLeft());
        sqlite3_bind_int(stmt, 5, obj.GetTop());
        sqlite3_bind_int(stmt, 6, obj.GetRight());
        sqlite3_bind_int(stmt, 7, obj.GetBottom());
        sqlite3_bind_int(stmt, 8, obj.GetSequence());
        sqlite3_bind_text(stmt, 9, obj.GetStyle().c_str(), -1, SQLITE_STATIC);
    }

    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    if (!ok) log_sql_err(m_db.get(), "SaveDiagramObject(step)");
    return ok;
}

bool SqliteStorageEngine::SaveDiagramLink(const DiagramLink& link) {
    if (!m_db) return false;

    const char* update_sql = "UPDATE t_diagramlinks SET Geometry = ?, Style = ?, Hidden = ?, Path = ? "
                             "WHERE DiagramID = ? AND ConnectorID = ?;";
    sqlite::Statement stmt(m_db.get(), update_sql);
    if (!stmt) { log_sql_err(m_db.get(), "SaveDiagramLink(UPDATE prepare)"); return false; }
    sqlite3_bind_text(stmt, 1, link.GetGeometry().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, link.GetStyle().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, link.IsHidden() ? 1 : 0);
    sqlite3_bind_text(stmt, 4, link.GetPath().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 5, link.GetDiagramID());
    sqlite3_bind_int(stmt, 6, link.GetConnectorID());
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    if (!ok) { log_sql_err(m_db.get(), "SaveDiagramLink(UPDATE step)"); return false; }
    if (sqlite3_changes(m_db.get()) > 0) return true;

    const int instId = link.GetInstanceID() > 0
        ? link.GetInstanceID()
        : next_table_id(m_db.get(), "t_diagramlinks", "Instance_ID");
    const char* insert_sql = "INSERT INTO t_diagramlinks (Instance_ID, DiagramID, ConnectorID, Geometry, Style, Hidden, Path) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?);";
    stmt = sqlite::Statement(m_db.get(), insert_sql);
    if (!stmt) { log_sql_err(m_db.get(), "SaveDiagramLink(INSERT prepare)"); return false; }
    sqlite3_bind_int(stmt, 1, instId);
    sqlite3_bind_int(stmt, 2, link.GetDiagramID());
    sqlite3_bind_int(stmt, 3, link.GetConnectorID());
    sqlite3_bind_text(stmt, 4, link.GetGeometry().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, link.GetStyle().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 6, link.IsHidden() ? 1 : 0);
    sqlite3_bind_text(stmt, 7, link.GetPath().c_str(), -1, SQLITE_TRANSIENT);
    ok = (sqlite3_step(stmt) == SQLITE_DONE);
    if (!ok) log_sql_err(m_db.get(), "SaveDiagramLink(INSERT step)");
    return ok;
}

bool SqliteStorageEngine::DeleteDiagramObject(int diagramId, int elementId) {
    if (!m_db) return false;
    const char* sql = "DELETE FROM t_diagramobjects WHERE Diagram_ID = ? AND Object_ID = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return false;
    sqlite3_bind_int(stmt, 1, diagramId);
    sqlite3_bind_int(stmt, 2, elementId);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    return ok;
}

bool SqliteStorageEngine::DeleteDiagramLink(int diagramId, int connectorId) {
    if (!m_db) return false;
    const char* sql = "DELETE FROM t_diagramlinks WHERE DiagramID = ? AND ConnectorID = ?;";
    sqlite::Statement stmt(m_db.get(), sql);
    if (!stmt) return false;
    sqlite3_bind_int(stmt, 1, diagramId);
    sqlite3_bind_int(stmt, 2, connectorId);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    return ok;
}

namespace {
// Runs each statement with `id` bound to its single parameter; stops at the first failure.
bool delete_rows_by_id(sqlite3* db, std::initializer_list<const char*> statements, int id) {
    for (const char* sql : statements) {
        sqlite::Statement stmt(db, sql);
        if (!stmt) return false;
        sqlite3_bind_int(stmt, 1, id);
        bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
        if (!ok) return false;
    }
    return true;
}
} // namespace

bool SqliteStorageEngine::DeleteElement(int elementId) {
    if (!m_db) return false;
    m_element_cache.erase(elementId);
    return delete_rows_by_id(m_db.get(), {
        "DELETE FROM t_operationparams WHERE OperationID IN (SELECT OperationID FROM t_operation WHERE Object_ID = ?);",
        "DELETE FROM t_operation WHERE Object_ID = ?;",
        "DELETE FROM t_attribute WHERE Object_ID = ?;",
        "DELETE FROM t_diagramobjects WHERE Object_ID = ?;",
        "DELETE FROM t_object WHERE Object_ID = ?;",
    }, elementId);
}

bool SqliteStorageEngine::DeleteConnector(int connectorId) {
    if (!m_db) return false;
    m_connector_cache.erase(connectorId);
    return delete_rows_by_id(m_db.get(), {
        "DELETE FROM t_diagramlinks WHERE ConnectorID = ?;",
        "DELETE FROM t_connector WHERE Connector_ID = ?;",
    }, connectorId);
}

std::string SqliteStorageEngine::SQLQuery(const std::string& sql) {
    if (!m_db) return "<EADATA></EADATA>";

    sqlite::Statement stmt(m_db.get(), sql.c_str());
    if (!stmt) {
        return "<EADATA><Error>" + utils::escape_xml(sqlite3_errmsg(m_db.get())) + "</Error></EADATA>";
    }

    std::ostringstream xml;
    xml << "<?xml version=\"1.0\"?>\n<EADATA version=\"1.0\" exporter=\"onlyArchitect\">\n  <Dataset_0>\n    <Data>\n";

    int cols = sqlite3_column_count(stmt);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        xml << "      <Row>\n";
        for (int i = 0; i < cols; ++i) {
            const char* col_name = sqlite3_column_name(stmt, i);
            const char* val = reinterpret_cast<const char*>(sqlite3_column_text(stmt, i));
            std::string c_name = col_name ? col_name : ("col_" + std::to_string(i));
            xml << "        <" << c_name << ">" << utils::escape_xml(val ? val : "") << "</" << c_name << ">\n";
        }
        xml << "      </Row>\n";
    }
    xml << "    </Data>\n  </Dataset_0>\n</EADATA>\n";

    return xml.str();
}

bool SqliteStorageEngine::Execute(const std::string& sql) {
    if (!m_db) return false;
    char* err_msg = nullptr;
    int rc = sqlite3_exec(m_db.get(), sql.c_str(), nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        if (err_msg) {
            std::cerr << "onlyArchitect SQLite Execute Error: " << err_msg << std::endl;
            sqlite3_free(err_msg);
        }
        return false;
    }
    return true;
}

bool SqliteStorageEngine::CreateNewRepository(const std::string& path) {
    if (!Open(path)) return false;

    // Clean-room minimal SQLite schema (15 core UML 2.5.1 interoperability tables + indexes).
    static const char* const kQeaSchema[] = {
#include "QeaSchema.inc"
    };

    if (!Execute("BEGIN;")) return false;
    for (const char* stmt : kQeaSchema) {
        if (!Execute(stmt)) {
            Execute("ROLLBACK;");
            return false;
        }
    }
    if (!Execute("INSERT OR IGNORE INTO usys_system (Property, Value) VALUES ('SCHEMA_FORMAT', 'onlyArchitect-QEA-1.0');"
                 "INSERT OR IGNORE INTO usys_system (Property, Value) VALUES ('UML_VERSION', '2.5.1');"
                 "COMMIT;")) {
        Execute("ROLLBACK;");
        return false;
    }

    // Create root Model Package
    Package root_model;
    root_model.SetName("Model");
    root_model.SetParentID(0);
    root_model.SetPackageGUID(utils::generate_guid());
    root_model.SetIsModel(true);
    return SavePackage(root_model);
}

} // namespace ea
