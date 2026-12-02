#pragma once

#include <string>
#include <memory>
#include <vector>
#include <unordered_map>
#include "ea/repository/SqliteHandle.hpp"
#include "ea/repository/StorageEngine.hpp"
#include "ea/model/DiagramObject.hpp"

namespace ea {

class SqliteStorageEngine : public StorageEngine {
public:
    SqliteStorageEngine();
    ~SqliteStorageEngine() override;

    bool Open(const std::string& path) override;
    void Close() override;
    bool IsOpen() const noexcept override { return m_db != nullptr; }
    const std::string& GetPath() const noexcept override { return m_path; }

    std::vector<std::shared_ptr<Package>> LoadRootPackages() override;
    std::shared_ptr<Package> LoadPackage(int package_id) override;
    std::shared_ptr<Package> LoadPackageByGuid(const Guid& guid) override;

    std::shared_ptr<Element> LoadElement(int element_id) override;
    std::shared_ptr<Element> LoadElementByGuid(const Guid& guid) override;

    std::shared_ptr<Diagram> LoadDiagram(int diagram_id) override;
    std::shared_ptr<Diagram> LoadDiagramByGuid(const Guid& guid) override;

    std::shared_ptr<Connector> LoadConnector(int connector_id) override;
    std::shared_ptr<Connector> LoadConnectorByGuid(const Guid& guid) override;

    bool SavePackage(Package& pkg) override;
    bool SaveElement(Element& elem) override;
    bool SaveConnector(Connector& conn) override;
    bool SaveDiagram(Diagram& diag) override;
    bool SaveDiagramObject(int diagramId, const DiagramObject& obj) override;
    bool SaveDiagramLink(const DiagramLink& link) override;

    bool DeleteDiagramObject(int diagramId, int elementId) override;
    bool DeleteDiagramLink(int diagramId, int connectorId) override;
    bool DeleteElement(int elementId) override;
    bool DeleteConnector(int connectorId) override;

    std::string SQLQuery(const std::string& sql) override;
    bool Execute(const std::string& sql) override;

    bool CreateNewRepository(const std::string& path) override;

private:
    void LoadPackageChildren(Package& pkg);
    void LoadElementDetails(Element& elem);
    bool SaveFeatures(Element& elem);   // attributes + operations, all-or-nothing
    bool SaveAttributes(Element& elem);
    bool SaveOperations(Element& elem);
    void LoadDiagramDetails(Diagram& diag);

    sqlite::Database m_db; // owns the connection: closed on Close() / destruction, never copied
    std::string m_path;

    // Cache to prevent duplicate loads & cycles
    std::unordered_map<int, std::shared_ptr<Package>> m_package_cache;
    std::unordered_map<int, std::shared_ptr<Element>> m_element_cache;
    std::unordered_map<int, std::shared_ptr<Diagram>> m_diagram_cache;
    std::unordered_map<int, std::shared_ptr<Connector>> m_connector_cache;
};

} // namespace ea
