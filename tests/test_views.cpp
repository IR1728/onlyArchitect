#ifdef NDEBUG
#undef NDEBUG
#endif
#include <QApplication>
#include <QPixmap>
#include <QFile>
#include <QDockWidget>
#include <QStackedWidget>
#include <QToolButton>
#include <QTableWidget>
#include <QTreeWidget>
#include <QShortcut>
#include <QTabWidget>
#include <QListWidget>
#include <QTemporaryDir>
#include <cassert>
#include <cstdlib>
#include <iostream>
#include "gui/MainWindow.hpp"
#include "gui/DiagramView.hpp"
#include "gui/RibbonBarWidget.hpp"
#include "ea/repository/Repository.hpp"
#include "gui/DarkTheme.hpp"
#include "gui/WorkspaceLayouts.hpp"
#include "gui/StartPageWidget.hpp"
#include "gui/LanguageManager.hpp"
#include "gui/NewDiagramDialog.hpp"
#include "gui/ProjectExport.hpp"
#include "ea/editor/ModelPatternService.hpp"
#include "ea/validation/ConnectionRules.hpp"
#include "ea/validation/DiagramSuggestions.hpp"
#include "ea/repository/EapxImporter.hpp"

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // Workspace layouts persist through QSettings; keep the test away from the user's config
    QTemporaryDir configDir;
    qputenv("XDG_CONFIG_HOME", configDir.path().toUtf8());
    QApplication app(argc, argv);
    app.setStyleSheet(ea::gui::GetStudioDarkStyleSheet());

    std::cout << "==========================================\n";
    std::cout << " Running onlyArchitect 8-Views Verification Suite\n";
    std::cout << "==========================================\n";

    {
        // Startup: always the start page, even when a saved workspace layout is restored on startup
        ea::gui::WorkspaceLayoutStore store;
        store.setLoadOnStartup(true);
        store.setLastApplied("Default");
        MainWindow startup;
        startup.show();
        auto* start = startup.findChild<ea::gui::StartPageWidget*>();
        assert(start && start->isVisible() && "the program opens on the start page");
        store.setLoadOnStartup(false);
        std::cout << "[Inicio] La aplicación arranca en la página de inicio\n";
    }

    MainWindow window;
    window.resize(1440, 900);
    window.show();

    const char* envShotDir = std::getenv("ONLYARCHITECT_SCREENSHOT_DIR");
    const QString shotDir = (envShotDir && *envShotDir) ? QString::fromUtf8(envShotDir) : QString();

    // 1. Probar Vista 1: Start Page de proto2.jpeg
    std::cout << "[Vista 1] Verificando Start Page (proto2.jpeg)...\n";
    window.switchWorkspace(MainWindow::WorkspaceStartPage);
    QPixmap welcomePix(1440, 900);
    window.render(&welcomePix);
    welcomePix.save(configDir.filePath("view1_startpage.png"));
    if (!shotDir.isEmpty()) welcomePix.save(shotDir + "/01_inicio_ribbon.png");

    // 2. Probar Vista: Model Builder de proto2.jpeg
    std::cout << "[Vista Model Builder] Verificando Model Builder...\n";
    window.switchWorkspace(MainWindow::WorkspaceModelBuilder);
    QPixmap mbPix(1440, 900);
    window.render(&mbPix);
    mbPix.save(configDir.filePath("view_model_builder.png"));
    if (!shotDir.isEmpty()) mbPix.save(shotDir + "/02_plantillas_builder.png");

    // 2. Probar Vista 2 & 3: Editor de Diagramas (UML Class / Behavior)
    std::cout << "[Vista 2 & 3] Verificando Editor de Diagramas...\n";
    window.switchWorkspace(MainWindow::WorkspaceDiagram);
    QPixmap diagPix(1440, 900);
    window.render(&diagPix);
    diagPix.save(configDir.filePath("view2_diagrams.png"));

    // 3. Probar Vista 6: Generador de Código y Documentación
    std::cout << "[Vista 6] Verificando Generador de Código y Documentación...\n";
    window.switchWorkspace(MainWindow::WorkspaceCodeGen);
    QPixmap codePix(1440, 900);
    window.render(&codePix);
    codePix.save(configDir.filePath("view6_codegen.png"));

    // 4. Probar Vista 7: Simulación y Depuración
    std::cout << "[Vista 7] Verificando Simulación y Depuración...\n";
    window.switchWorkspace(MainWindow::WorkspaceSimulation);
    QPixmap simPix(1440, 900);
    window.render(&simPix);
    simPix.save(configDir.filePath("view7_simulation.png"));

    // 5. Probar Vista 8: Modo Boceto / Pizarra de Colaboración
    std::cout << "[Vista 8] Verificando Pizarra de Colaboración...\n";
    window.switchWorkspace(MainWindow::WorkspaceWhiteboard);
    QPixmap boardPix(1440, 900);
    window.render(&boardPix);
    boardPix.save(configDir.filePath("view8_whiteboard.png"));

    // 6. Prueba opcional de apertura y renderizado de un .eapx externo (ONLYARCHITECT_SAMPLE_EAPX)
    const char* envEapx = std::getenv("ONLYARCHITECT_SAMPLE_EAPX");
    std::string eapx_file = (envEapx && *envEapx) ? std::string(envEapx) : std::string{};
    if (!eapx_file.empty() && QFile::exists(QString::fromStdString(eapx_file))) {
        std::cout << "[Vista Casos de Uso] Abriendo DiagramaCasosUsoExamen.eapx...\n";
        bool ok = window.openFile(QString::fromStdString(eapx_file));
        assert(ok && "No se pudo abrir DiagramaCasosUsoExamen.eapx");
        window.switchWorkspace(MainWindow::WorkspaceDiagram);
        QPixmap ucPix(1440, 900);
        window.render(&ucPix);
        ucPix.save(configDir.filePath("view_diagrama_casos_uso.png"));
    }

    // 7. Cinta: 5 pestañas limpias en español y botones conectados a las ventanas de análisis
    std::cout << "[Cinta] Verificando pestañas y botones de la cinta...\n";
    auto* ribbon = window.findChild<ea::gui::RibbonBarWidget*>();
    assert(ribbon);
    auto* ribbonStack = ribbon->findChild<QStackedWidget*>();
    assert(ribbonStack && ribbonStack->count() == 5);
    assert(ribbon->findChild<QTabBar*>()->tabText(ea::gui::RibbonBarWidget::TabDesign) == "Modelado");

    auto findButton = [](QWidget* page, const QString& label) -> QToolButton* {
        for (auto* b : page->findChildren<QToolButton*>()) {
            if (b->text().endsWith(label)) return b;
        }
        return nullptr;
    };
    ribbon->setCurrentTab(ea::gui::RibbonBarWidget::TabDesign);
    assert(findButton(ribbonStack->currentWidget(), "Auto-Layout") && "Diagramar tab must show Auto-Layout");
    assert(!findButton(ribbonStack->currentWidget(), "Detener") && "Diagramar tab must not show simulation controls");

    auto dockNamed = [&window](const QString& title) -> QDockWidget* {
        for (auto* d : window.findChildren<QDockWidget*>()) {
            if (d->windowTitle() == title) return d;
        }
        return nullptr;
    };
    struct RibbonCase { int tab; QString button; QString dock; };
    const RibbonCase cases[] = {
        {ea::gui::RibbonBarWidget::TabStart, "Buscar en proyecto", "Buscar en proyecto"},
        {ea::gui::RibbonBarWidget::TabTools, "Trazabilidad", "Trazabilidad"},
        {ea::gui::RibbonBarWidget::TabTools, "Matriz", "Matriz de relaciones"},
        {ea::gui::RibbonBarWidget::TabTools, "Especificaciones", "Especificaciones"},
    };
    for (const auto& c : cases) {
        auto* dock = dockNamed(c.dock);
        assert(dock && !dock->isVisible());
        ribbon->setCurrentTab(c.tab);
        auto* btn = findButton(ribbonStack->currentWidget(), c.button);
        assert(btn);
        btn->click();
        assert(dock->isVisible());
        std::cout << "  - " << c.button.toStdString() << " -> " << c.dock.toStdString() << ": OK\n";
    }

    // Las ventanas conectadas muestran datos reales del modelo abierto.
    // Si no existe un modelo .qea de muestra externo, creamos un modelo temporal para probarlas igual.
    int traceTargetId = 88;
    auto* search = window.findChild<ea::gui::ModelSearchWidget*>();
    search->runSearch(ea::desktop::PredefinedSearchType::ClassesAndInterfaces, "Account");
    int hits = search->findChild<QTableWidget*>()->rowCount();
    if (hits == 0) {
        const QString tempModelPath = configDir.filePath("test_views_sample.qea");
        ea::Repository seedRepo;
        const bool created = seedRepo.CreateRepository(tempModelPath.toStdString());
        assert(created);
        auto rootPkg = seedRepo.GetModels().GetAt(0);
        assert(rootPkg);
        ea::Element accountElem;
        accountElem.SetName("Account");
        accountElem.SetType(ea::ObjectType::Class);
        accountElem.SetPackageID(rootPkg->GetPackageID());
        auto saved = seedRepo.AddElement(accountElem);
        assert(saved);
        traceTargetId = saved->GetElementID();
        seedRepo.CloseFile();

        const bool opened = window.openFile(tempModelPath);
        assert(opened);
        search->runSearch(ea::desktop::PredefinedSearchType::ClassesAndInterfaces, "Account");
        hits = search->findChild<QTableWidget*>()->rowCount();
    }
    std::cout << "  - Find in Project 'Account': " << hits << " resultados\n";
    assert(hits > 0);

    auto* trace = window.findChild<ea::gui::FocusAndTraceabilityWidget*>();
    auto* traceTree = trace->findChild<QTreeWidget*>();
    traceTree->clear();
    window.findChild<ModelTreeWidget*>()->elementSelected(traceTargetId);
    std::cout << "  - Traceability tras seleccionar elemento " << traceTargetId << ": " << traceTree->topLevelItemCount() << " raíz\n";
    assert(traceTree->topLevelItemCount() == 1);

    // 8. Selectores de ventanas Alt+1 .. Alt+7
    std::cout << "[Alt+1..7] Verificando selectores de ventanas...\n";
    QShortcut* altShortcuts[7] = {};
    for (auto* sc : window.findChildren<QShortcut*>()) {
        for (int i = 0; i < 7; ++i) {
            if (sc->key() == QKeySequence(Qt::ALT | Qt::Key(Qt::Key_1 + i))) altShortcuts[i] = sc;
        }
    }
    for (int i = 0; i < 7; ++i) {
        assert(altShortcuts[i] && "Missing Alt+N shortcut");
        emit altShortcuts[i]->activated();
        auto* selector = window.findChild<ea::gui::WindowSelectorDialog*>();
        assert(selector && selector->isVisible());
        assert(selector->findChild<QTabWidget*>()->currentIndex() == i);
        if (i == 0) {
            selector->grab().save(configDir.filePath("view_window_selector_alt1.png"));
        }
        selector->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    std::cout << "  - Alt+1..Alt+7 abren su selector: OK\n";

    auto* searchDock = dockNamed("Buscar en proyecto");
    searchDock->hide();
    ribbon->setCurrentTab(ea::gui::RibbonBarWidget::TabStart);
    findButton(ribbonStack->currentWidget(), "Diseño")->click();
    auto* designSelector = window.findChild<ea::gui::WindowSelectorDialog*>();
    assert(designSelector && designSelector->findChild<QTabWidget*>()->currentIndex() == 0);
    QToolButton* searchItem = nullptr;
    int unavailable = 0;
    for (auto* b : designSelector->findChildren<QToolButton*>()) {
        if (b->text() == "Search") searchItem = b;
        if (!b->isEnabled()) ++unavailable;
    }
    assert(searchItem && searchItem->isEnabled());
    searchItem->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    assert(searchDock->isVisible());
    std::cout << "  - Inicio > Ventanas > Diseño > Search abre Buscar en proyecto (" << unavailable
              << " ventanas aún no disponibles, deshabilitadas)\n";

    // 9. Workspace layouts
    std::cout << "[Workspace Layouts] Verificando aplicar, guardar y restaurar...\n";
    assert(window.applyWorkspaceLayout("Clear"));
    for (auto* d : window.findChildren<QDockWidget*>()) assert(!d->isVisible());
    assert(window.applyWorkspaceLayout("Default"));
    assert(dockNamed("Explorador")->isVisible() && dockNamed("Propiedades")->isVisible());
    assert(!searchDock->isVisible());
    assert(!window.applyWorkspaceLayout("Wide View") && "Wide View needs auto-hide windows");

    window.runWindowCommand("relationship_matrix");
    window.saveCurrentLayoutAs("Mi layout");
    assert(window.applyWorkspaceLayout("Clear"));
    assert(!dockNamed("Matriz de relaciones")->isVisible());
    assert(window.applyWorkspaceLayout("Mi layout"));
    assert(dockNamed("Matriz de relaciones")->isVisible() && dockNamed("Explorador")->isVisible());
    ea::gui::WorkspaceLayoutStore store;
    assert(store.lastApplied() == "Mi layout");

    window.openWorkspaceLayoutDialog();
    auto* layoutDialog = window.findChild<ea::gui::WorkspaceLayoutDialog*>();
    assert(layoutDialog && layoutDialog->isVisible());
    bool listed = false;
    for (auto* item : layoutDialog->findChild<QListWidget*>()->findItems("Mi layout", Qt::MatchStartsWith)) {
        listed = item != nullptr;
    }
    assert(listed);
    layoutDialog->close();
    store.removeUserLayout("Mi layout");
    assert(!store.hasUserLayout("Mi layout"));
    std::cout << "  - Clear, Default, guardar 'Mi layout', aplicarlo y listarlo en el diálogo: OK\n";

    // 10. Exportación rápida (PDF, portapapeles, PNGs) y TikZ
    std::cout << "[Exportar] Verificando PDF rápido, portapapeles, TikZ y plantillas UV...\n";
    ribbon->setCurrentTab(ea::gui::RibbonBarWidget::TabPublish);
    assert(findButton(ribbonStack->currentWidget(), "PDF rápido") && "Exportar tab must offer PDF rápido");
    assert(findButton(ribbonStack->currentWidget(), "Copiar imagen") && "Exportar tab must offer Copiar imagen");
    QToolButton* tikzButton = findButton(ribbonStack->currentWidget(), "TikZ (LaTeX)");
    assert(tikzButton && tikzButton->isEnabled() && "Exportar tab must offer TikZ (LaTeX)");
    if (!shotDir.isEmpty()) {
        window.switchWorkspace(MainWindow::WorkspaceDiagram);
        QPixmap publishPix2(1440, 900);
        window.render(&publishPix2);
        publishPix2.save(shotDir + "/03_ribbon_exportar.png");

        ea::Repository dlgRepo;
        if (dlgRepo.CreateRepository(configDir.filePath("after_dlg.qea").toStdString())) {
            const int rootId = dlgRepo.GetModels().GetAt(0)->GetPackageID();
            NewDiagramDialog dlg(dlgRepo, rootId, &window);
            dlg.resize(520, 520);
            dlg.show();
            QCoreApplication::processEvents();
            dlg.grab().save(shotDir + "/04_nuevo_diagrama.png");
            dlg.close();
        }
    }
    QPixmap publishPix(1440, 900);
    window.render(&publishPix);
    publishPix.save(configDir.filePath("view_publish_tikz.png"));
    if (!shotDir.isEmpty()) {
        publishPix.save(shotDir + "/view_publish_tikz.png");
    }

    // Check real UV templates + PDF/clipboard/PNG-folder export
    {
        ea::Repository uvRepo;
        const QString uvPath = configDir.filePath("uv_templates.qea");
        assert(uvRepo.CreateRepository(uvPath.toStdString()));
        const auto sad = ea::editor::ModelPatternService::instantiateById(uvRepo, 0, "proyecto_uv_sad");
        assert(sad.ok && sad.diagramsCreated == 4 && sad.elementsCreated >= 16);

        struct TplShot { const char* id; const char* file; };
        const TplShot tplShots[] = {
            {"uc_sistema_uv", "05_tpl_casos_uso.png"},
            {"cls_mvc_capas", "06_tpl_clases_mvc.png"},
            {"seq_bce", "07_tpl_secuencia_bce.png"},
            {"act_paralelo", "08_tpl_actividad_fork_join.png"},
            {"deploy_web", "09_tpl_despliegue.png"},
        };
        for (const auto& t : tplShots) {
            const auto r = ea::editor::ModelPatternService::instantiateById(uvRepo, 0, t.id);
            assert(r.ok && r.diagramId > 0);
            auto diag = uvRepo.GetDiagramByID(r.diagramId);
            assert(diag);
            DiagramView view(diag, uvRepo);
            if (!shotDir.isEmpty()) {
                view.exportToPng(shotDir + "/" + QString::fromLatin1(t.file));
            }
            if (std::string(t.id) == "uc_sistema_uv") {
                const QString pdfPath = configDir.filePath("casos_uso.pdf");
                assert(view.exportToPdf(pdfPath));
                assert(QFileInfo(pdfPath).size() > 1000);
                assert(view.copyToClipboard());
            }
        }

        ea::gui::ProjectExportOptions opts;
        opts.format = ea::project_export::Format::Pdf;
        opts.filePath = configDir.filePath("entrega_uv.pdf");
        opts.alsoExportPngFolder = true;
        const auto rep = ea::gui::exportProject(uvRepo, opts);
        assert(rep.written && rep.exported == 9 && !rep.pngFolderPath.isEmpty());
        assert(QDir(rep.pngFolderPath).entryList({"*.png"}, QDir::Files).size() == 9);
        std::cout << "  - Plantillas UV (4 vistas SAD + 5 ejemplos), PDF rápido, portapapeles y carpeta PNG: OK\n";

        // Bloque 3 verification: smart connector suggestions, diagram quality tips, duplicate/align/distribute, and Auto-Layout
        {
            ea::Element actor, uc, cls, iface;
            actor.SetElementID(1); actor.SetType(ea::ObjectType::Actor); actor.SetName("Usuario");
            uc.SetElementID(2); uc.SetType(ea::ObjectType::UseCase); uc.SetName("Comprar");
            cls.SetElementID(3); cls.SetType(ea::ObjectType::Class); cls.SetName("Repo");
            iface.SetElementID(4); iface.SetType(ea::ObjectType::Interface); iface.SetName("IRepo");
            const auto auc = ea::validation::suggest_connections(actor, uc, ea::DiagramType::UseCase);
            assert(auc.size() == 1 && auc.front().type == ea::ConnectorType::Association);
            const auto ci = ea::validation::suggest_connections(cls, iface, ea::DiagramType::Logical);
            assert(!ci.empty() && ci.front().type == ea::ConnectorType::Realization && ci.front().recommended);

            // Quality suggestions: messy diagram with empty class + overlap + unconnected actor
            const int pkgId = uvRepo.GetModels().GetAt(0)->GetPackageID();
            auto messy = uvRepo.CreateDiagram(pkgId, "SugerenciasTest", ea::DiagramType::Logical);
            DiagramView mv(messy, uvRepo);
            const int id1 = mv.addElement(ea::ObjectType::Class, "A", QPointF(100, 100));
            const int id2 = mv.addElement(ea::ObjectType::Class, "B", QPointF(110, 110)); // overlaps A
            assert(id1 > 0 && id2 > 0);
            const auto tips = ea::validation::analyze_diagram(*messy, uvRepo);
            bool sawOverlap = false, sawEmpty = false;
            for (const auto& t : tips) {
                if (t.title.find("encimados") != std::string::npos) sawOverlap = true;
                if (t.title.find("sin atributos") != std::string::npos) sawEmpty = true;
            }
            assert(sawOverlap && sawEmpty);

            // Duplicate (Ctrl+D), align & distribute
            mv.elementItem(id1)->setSelected(true);
            mv.elementItem(id2)->setSelected(false);
            mv.duplicateSelection();
            assert(messy->GetDiagramObjects().size() == 3);
            for (auto* it : mv.scene()->items()) {
                if (auto* e = dynamic_cast<DiagramElementItem*>(it)) e->setSelected(true);
            }
            mv.alignSelection(DiagramView::AlignMode::Top);
            mv.distributeSelection(true);
            const int yTop0 = mv.elementItem(id1)->geometry().top;
            const int yTop1 = mv.elementItem(id2)->geometry().top;
            assert(yTop0 == yTop1);

            // Visual Auto-Layout before/after verification when screenshot dir is provided
            if (!shotDir.isEmpty()) {
                auto ucRes = ea::editor::ModelPatternService::instantiateById(uvRepo, 0, "act_paralelo");
                auto ucDiag = uvRepo.GetDiagramByID(ucRes.diagramId);
                DiagramView av(ucDiag, uvRepo);
                av.exportToPng(shotDir + "/10_autolayout_actividad_antes.png");
                av.applyAutoLayout();
                av.exportToPng(shotDir + "/11_autolayout_actividad_despues.png");

                auto clsRes = ea::editor::ModelPatternService::instantiateById(uvRepo, 0, "cls_mvc_capas");
                auto clsDiag = uvRepo.GetDiagramByID(clsRes.diagramId);
                DiagramView cv(clsDiag, uvRepo);
                cv.applyAutoLayout();
                cv.exportToPng(shotDir + "/12_autolayout_clases_mvc.png");

                auto seqRes = ea::editor::ModelPatternService::instantiateById(uvRepo, 0, "seq_bce");
                auto seqDiag = uvRepo.GetDiagramByID(seqRes.diagramId);
                DiagramView sv(seqDiag, uvRepo);
                sv.applyAutoLayout();
                sv.exportToPng(shotDir + "/13_autolayout_secuencia.png");
            }
            std::cout << "  - Bloque 3 (suggest_connections, analyze_diagram, Duplicar, Alinear, Distribuir, Auto-Layout): OK\n";

            // Live JSON i18n verification (ES -> EN -> ES)
            assert(ea::gui::LanguageManager::instance().setLanguage("en", false));
            QCoreApplication::processEvents();
            assert(ribbon->findChild<QTabBar*>()->tabText(ea::gui::RibbonBarWidget::TabStart) == "Start");
            assert(ribbon->findChild<QTabBar*>()->tabText(ea::gui::RibbonBarWidget::TabDesign) == "Modeling");
            assert(ribbon->findChild<QTabBar*>()->tabText(ea::gui::RibbonBarWidget::TabPublish) == "Export");
            assert(dockNamed("Explorer") && dockNamed("Properties"));
            const auto enCatalog = ea::editor::ModelPatternService::catalog();
            bool sawArchKits = false;
            for (const auto& p : enCatalog) {
                if (p.category == "Architecture Kits") sawArchKits = true;
            }
            assert(sawArchKits);
            const auto enSugg = ea::validation::suggest_connections(cls, iface, ea::DiagramType::Logical);
            assert(!enSugg.empty() && enSugg.front().label.find("Realization") != std::string::npos);
            const auto enTips = ea::validation::analyze_diagram(*messy, uvRepo);
            bool sawEnOverlap = false;
            for (const auto& t : enTips) {
                if (t.title.find("overlapping") != std::string::npos) sawEnOverlap = true;
            }
            assert(sawEnOverlap);
            if (!shotDir.isEmpty()) {
                window.switchWorkspace(MainWindow::WorkspaceStartPage);
                ribbon->setCurrentTab(ea::gui::RibbonBarWidget::TabStart);
                QPixmap enPix(1440, 900);
                window.render(&enPix);
                enPix.save(shotDir + "/14_ui_english.png");
            }
            assert(ea::gui::LanguageManager::instance().setLanguage("es", false));
            QCoreApplication::processEvents();
            assert(ribbon->findChild<QTabBar*>()->tabText(ea::gui::RibbonBarWidget::TabDesign) == "Modelado");
            std::cout << "  - i18n JSON en vivo (ES ↔ EN, Ribbon + Docks + Core + Templates): OK\n";
        }
    }
    // The MainWindow slot opens a modal file dialog; detach it and count the signal instead
    QObject::disconnect(ribbon, &ea::gui::RibbonBarWidget::exportTikzClicked, &window, nullptr);
    int tikzClicks = 0;
    QObject::connect(ribbon, &ea::gui::RibbonBarWidget::exportTikzClicked, [&tikzClicks]() { ++tikzClicks; });
    tikzButton->click();
    assert(tikzClicks == 1);

    {
        ea::Repository tikzRepo;
        assert(tikzRepo.CreateRepository(configDir.filePath("tikz.qea").toStdString()));
        const int root = tikzRepo.GetModels().GetAt(0)->GetPackageID();
        auto pkg = tikzRepo.CreatePackage(root, "Dominio");
        ea::Element cls;
        cls.SetType(ea::ObjectType::Class);
        cls.SetName("Pedido");
        cls.SetPackageID(pkg->GetPackageID());
        auto pedido = tikzRepo.AddElement(cls);
        auto diagram = tikzRepo.CreateDiagram(pkg->GetPackageID(), "Clases", ea::DiagramType::Logical);
        auto obj = std::make_shared<ea::DiagramObject>();
        obj->SetDiagramID(diagram->GetDiagramID());
        obj->SetElementID(pedido->GetElementID());
        obj->SetLeft(100); obj->SetRight(270); obj->SetTop(-80); obj->SetBottom(-180);
        assert(tikzRepo.AddElementToDiagram(*diagram, obj));

        DiagramView tikzView(diagram, tikzRepo);
        const QString texPath = configDir.filePath("pedido.tex");
        assert(tikzView.exportToTikz(texPath));
        QFile tex(texPath);
        assert(tex.open(QIODevice::ReadOnly));
        const QByteArray content = tex.readAll();
        // painted by the canvas itself: one picture, text as the canvas's own glyphs
        assert(content.contains("\\documentclass{standalone}") && content.contains("\\begin{tikzpicture}[x=1pt,y=1pt]"));
        assert(content.contains("\\copy\\csname oagb") && content.contains("\\pgftext[left,base"));
        assert(!tikzView.exportToTikz(configDir.filePath("no/existe/pedido.tex")) && "unwritable path must fail");
    }
    std::cout << "  - Botón TikZ en Publish emite la señal; DiagramView::exportToTikz escribe el .tex: OK\n";

    std::cout << "==========================================\n";
    std::cout << " TODAS LAS VISTAS VERIFICADAS CON ÉXITO!  \n";
    std::cout << "==========================================\n";
    return 0;
}
