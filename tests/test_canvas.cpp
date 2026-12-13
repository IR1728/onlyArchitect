#ifdef NDEBUG
#undef NDEBUG
#endif
// Canvas features on the real widgets: zoom limits (view + slider), grid snapping while dragging,
// the eight resize handles, marquee selection, dragging elements from the Model Explorer.
#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QSlider>
#include <QTreeWidget>
#include <QUndoStack>
#include <QWheelEvent>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include "ea/repository/Repository.hpp"
#include "gui/DiagramConnectorItem.hpp"
#include <QStandardPaths>
#include <QProcess>
#include <fstream>
#include "gui/ProjectExport.hpp"
#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/diagram/ObjectStyle.hpp"
#include "gui/DiagramView.hpp"
#include "gui/ElementDrag.hpp"
#include "gui/MainWindow.hpp"
#include "gui/ModelTreeWidget.hpp"

namespace fs = std::filesystem;

namespace {

void mouse(DiagramView& view, QEvent::Type type, QPointF scenePos, Qt::MouseButtons buttons,
           Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const QPointF at = view.mapFromScene(scenePos);
    QMouseEvent e(type, at, view.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, mods);
    QApplication::sendEvent(view.viewport(), &e);
}

void drag(DiagramView& view, QPointF from, QPointF to, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    mouse(view, QEvent::MouseButtonPress, from, Qt::LeftButton, mods);
    mouse(view, QEvent::MouseMove, (from + to) / 2, Qt::LeftButton, mods);
    mouse(view, QEvent::MouseMove, to, Qt::LeftButton, mods);
    mouse(view, QEvent::MouseButtonRelease, to, Qt::NoButton, mods);
}

// What Qt delivers for a real drag: enter (must be accepted), then drop
void dropOn(DiagramView& view, const QMimeData* mime, QPointF scenePos) {
    const QPoint at = view.mapFromScene(scenePos);
    QDragEnterEvent enter(at, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &enter);
    assert(enter.isAccepted() && "the canvas accepts explorer elements");
    QDropEvent drop(QPointF(at), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &drop);
}

int selectedCount(DiagramView& view) {
    int n = 0;
    for (auto* i : view.scene()->selectedItems()) n += dynamic_cast<DiagramElementItem*>(i) != nullptr;
    return n;
}

} // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    std::cout << "==========================================\n";
    std::cout << " Running onlyArchitect Canvas Tests\n";
    std::cout << "==========================================\n";

    fs::path db = fs::temp_directory_path() / "onlyarchitect_test_canvas.qea";
    fs::remove(db);
    int pkg = 0, loose = 0, linked = 0;
    {
        ea::Repository repo;
        assert(repo.CreateRepository(db.string()));
        pkg = repo.GetModels().GetAt(0)->GetPackageID();
        for (auto [name, id] : {std::pair<const char*, int*>{"Factura", &loose}, {"Cliente", &linked}}) {
            ea::Element e;
            e.SetType(ea::ObjectType::Class);
            e.SetName(name);
            e.SetPackageID(pkg);
            *id = repo.AddElement(e)->GetElementID();
        }
        ea::Connector c;
        c.SetType(ea::ConnectorType::Association);
        c.SetClientID(loose);
        c.SetSupplierID(linked);
        assert(repo.AddConnector(c));
        repo.CloseFile();
    }

    {
    MainWindow window;
    window.resize(1400, 900);
    window.show();
    assert(window.openFile(QString::fromStdString(db.string())));
    const int diagramId = window.createDiagram(pkg, "Lienzo", "class");
    DiagramView* view = nullptr;
    for (auto* v : window.findChildren<DiagramView*>()) if (v->getDiagramId() == diagramId) view = v;
    assert(view);
    view->resize(1000, 800);
    QApplication::processEvents();

    // 1. Zoom limits: view, wheel and status-bar slider
    QSlider* slider = nullptr;
    for (auto* s : window.findChildren<QSlider*>()) if (s->toolTip().startsWith("Zoom")) slider = s;
    assert(slider && slider->minimum() == 10 && slider->maximum() == 400);
    view->setZoom(10.0);
    assert(view->zoom() == 4.0 && slider->value() == 400);
    for (int i = 0; i < 40; ++i) view->zoomOut();
    assert(std::abs(view->zoom() - 0.1) < 1e-9 && slider->value() == 10);
    slider->setValue(150);
    assert(std::abs(view->zoom() - 1.5) < 1e-9);
    QWheelEvent wheel(QPointF(10, 10), QPointF(10, 10), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ControlModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(view->viewport(), &wheel);
    assert(std::abs(view->zoom() - 1.8) < 1e-9 && slider->value() == 180);
    view->resetZoom();
    assert(view->zoom() == 1.0 && slider->value() == 100);
    std::cout << "  ✓ Zoom 10 %–400 % from buttons, Ctrl+wheel and slider, kept in sync\n";

    // 2. Snapping while dragging (programmatic placement is exact)
    const int a = view->addElement(ea::ObjectType::Class, "A", QPointF(103, 207));
    auto* itemA = view->elementItem(a);
    assert(itemA->pos() == QPointF(103, 207));
    const int stepsBefore = view->undoStack()->count();
    drag(*view, itemA->pos() + QPointF(60, 50), itemA->pos() + QPointF(60 + 37, 50 + 23));
    assert(std::fmod(itemA->pos().x(), 10) == 0 && std::fmod(itemA->pos().y(), 10) == 0 && "snapped to the grid");
    assert(itemA->pos() == QPointF(140, 230) && view->undoStack()->count() == stepsBefore + 1);
    view->undoStack()->undo();
    assert(itemA->pos() == QPointF(103, 207));
    view->setSnapToGrid(false);
    drag(*view, itemA->pos() + QPointF(60, 50), itemA->pos() + QPointF(60 + 37, 50 + 23));
    assert(itemA->pos() == QPointF(140, 230) && "without snapping the symbol follows the mouse exactly");
    view->setSnapToGrid(true);
    view->undoStack()->undo();
    std::cout << "  ✓ Dragging snaps to the 10 px grid (undoable); snapping can be switched off\n";

    // 3. Eight resize handles
    view->scene()->clearSelection();
    itemA->setSelected(true);
    const auto start = itemA->sceneBox();
    drag(*view, QPointF(start.left, start.top), QPointF(start.left - 33, start.top - 47)); // top-left corner
    auto box = itemA->sceneBox();
    assert(box.right == start.right && box.bottom == start.bottom && "the opposite corner stays");
    assert(box.left == 70 && box.top == 160 && "moved edges snap");
    view->undoStack()->undo();
    assert(itemA->sceneBox() == start);
    const double midY = (start.top + start.bottom) / 2;
    drag(*view, QPointF(start.right, midY), QPointF(start.right + 52, midY + 80)); // right edge
    box = itemA->sceneBox();
    assert(box.left == start.left && box.top == start.top && box.bottom == start.bottom && box.right == 330);
    drag(*view, QPointF(box.right, midY), QPointF(box.left - 500, midY));
    assert(itemA->sceneBox().width() == ea::editor::MinSymbolSize && "never smaller than the minimum");
    view->undoStack()->undo();
    view->undoStack()->undo();
    assert(itemA->sceneBox() == start);
    itemA->setSelected(false);
    drag(*view, QPointF(start.right, start.bottom), QPointF(start.right + 40, start.bottom + 40));
    assert(itemA->sceneBox().width() == start.width() && "no handles on unselected symbols: that was a move");
    view->undoStack()->undo();
    std::cout << "  ✓ Eight handles: corners and edges resize with snapping, minimum size, undo\n";

    // 4. Marquee selection on the background
    const int b = view->addElement(ea::ObjectType::Class, "B", QPointF(400, 200));
    const int c = view->addElement(ea::ObjectType::Class, "C", QPointF(400, 450));
    (void)b;
    view->scene()->clearSelection();
    drag(*view, QPointF(50, 150), QPointF(620, 350)); // left→right around A and B
    assert(selectedCount(*view) == 2 && !view->elementItem(c)->isSelected());
    drag(*view, QPointF(450, 470), QPointF(380, 430), Qt::ControlModifier); // right→left crossing C, added
    assert(selectedCount(*view) == 3);
    drag(*view, QPointF(800, 700), QPointF(900, 760)); // empty area: clears
    assert(selectedCount(*view) == 0);
    bool marqueeLeftover = false;
    for (auto* i : view->scene()->items()) marqueeLeftover = marqueeLeftover || i->zValue() == 1000;
    assert(!marqueeLeftover);
    std::cout << "  ✓ Marquee: enclosing left→right, crossing right→left, Ctrl adds, no leftovers\n";

    // 5. Drag from the Model Explorer
    view->addElement(ea::ObjectType::Class, "placeholder", QPointF(700, 100)); // unrelated symbol
    auto* tree = window.findChild<ModelTreeWidget*>()->findChild<QTreeWidget*>();
    const auto hits = tree->model()->match(tree->model()->index(0, 0), Qt::DisplayRole, "Factura", 1,
                                           Qt::MatchContains | Qt::MatchRecursive);
    assert(hits.size() == 1);
    std::unique_ptr<QMimeData> payload(tree->model()->mimeData({hits.first()}));
    assert(payload && ea::gui::decodeElementDrag(payload.get()) == loose && "the explorer drags element ids");
    // Cliente first (no relationship drawn yet), then Factura: the association between them appears
    std::unique_ptr<QMimeData> clienteDrag(ea::gui::encodeElementDrag(linked));
    dropOn(*view, clienteDrag.get(), QPointF(150, 600));
    dropOn(*view, payload.get(), QPointF(500, 650));
    assert(view->elementItem(loose) && view->elementItem(linked));
    int connectors = 0;
    for (auto* i : view->scene()->items()) connectors += dynamic_cast<DiagramConnectorItem*>(i) != nullptr;
    assert(connectors == 1 && "its relationship to a symbol already there is drawn");
    view->undoStack()->undo();
    connectors = 0;
    for (auto* i : view->scene()->items()) connectors += dynamic_cast<DiagramConnectorItem*>(i) != nullptr;
    assert(!view->elementItem(loose) && connectors == 0);
    view->undoStack()->redo();
    QString refused;
    QObject::connect(view, &DiagramView::editFailed, [&refused](const QString& m) { refused = m; });
    const int steps = view->undoStack()->count();
    assert(!view->placeElement(loose, QPointF(800, 300)) && !refused.isEmpty() && view->undoStack()->count() == steps);
    std::cout << "  ✓ Explorer → canvas: placed where dropped with its relationships; undo; no duplicates\n";

    // 5b. Bendpoints: a plain drag on a line never bends it; Ctrl+drag adds a bendpoint (undoable)
    {
        DiagramConnectorItem* line = nullptr;
        for (auto* i : view->scene()->items()) {
            if (auto* c = dynamic_cast<DiagramConnectorItem*>(i)) line = c;
        }
        assert(line && line->getDiagramLink());
        line->getDiagramLink()->SetPath("");
        line->updatePosition();
        // straight line between the two symbols: the midpoint of their centres lies on it
        const QPointF on = (view->elementItem(loose)->sceneBoundingRect().center() +
                            view->elementItem(linked)->sceneBoundingRect().center()) / 2;
        assert(view->scene()->itemAt(on, QTransform()) == line);
        drag(*view, on, on + QPointF(0, 80));
        assert(line->getDiagramLink()->GetPath().empty() && "plain drag: no bendpoint");
        const int before = view->undoStack()->count();
        drag(*view, on, on + QPointF(0, 80), Qt::ControlModifier);
        assert(!line->getDiagramLink()->GetPath().empty() && "Ctrl+drag adds a bendpoint");
        assert(line->isSelected() && "Ctrl does not toggle the line's selection off");
        assert(view->undoStack()->count() == before + 1);
        view->undoStack()->undo();
        assert(line->getDiagramLink()->GetPath().empty());
    }
    std::cout << "  ✓ Bendpoints: plain drag leaves the line straight, Ctrl+drag bends it, undo\n";

    // 5c. Symbol colors (right click → Color): one undoable step for every selected symbol, kept in
    //     EA's ObjectStyle, shown in exports; "Restablecer" on one of the selection resets them all
    {
        const auto styleOf = [&](int id) { return view->elementItem(id)->getDiagramObject()->GetStyle(); };
        const int steps = view->undoStack()->index();
        assert(view->setSymbolColor({loose, linked}, SymbolColorPart::Fill, QColor("#336699")));
        assert(view->setSymbolColor({loose}, SymbolColorPart::Line, QColor("#cc3300")));
        assert(view->undoStack()->index() == steps + 2 && "one step per color change, however many symbols");
        assert(ea::style::symbol_colors(styleOf(loose)) ==
               (ea::style::SymbolColors{ea::style::Rgb{0x336699}, ea::style::Rgb{0xcc3300}}));
        assert(ea::style::symbol_colors(styleOf(linked)).fill == ea::style::Rgb{0x336699});
        assert(!view->setSymbolColor({loose}, SymbolColorPart::Line, QColor("#cc3300")) && "no change, no step");

        ea::Repository files; // the exporters read elements from the file, the colors from the diagram
        assert(files.OpenFile(db.string()));
        const std::string svg = ea::DiagramRenderer().RenderToSVG(*view->getDiagram(), files);
        assert(svg.find("#336699") != std::string::npos && svg.find("#cc3300") != std::string::npos);
        files.CloseFile();

        view->scene()->clearSelection();
        view->elementItem(loose)->setSelected(true);
        view->elementItem(linked)->setSelected(true);
        emit view->elementItem(loose)->colorChangeRequested(loose, SymbolColorPart::Reset); // the menu's reset
        assert(styleOf(loose).find("BCol") == std::string::npos && styleOf(linked).find("BCol") == std::string::npos);
        view->undoStack()->undo(); // back to both colored
        assert(ea::style::symbol_colors(styleOf(linked)).fill == ea::style::Rgb{0x336699});
        view->undoStack()->undo();
        view->undoStack()->undo();
        assert(styleOf(loose).find("BCol") == std::string::npos && styleOf(loose).find("LCol") == std::string::npos);
    }
    std::cout << "  ✓ Symbol colors: fill / outline for the selection, one undo step, SVG export, reset\n";

    // 5d. Export the whole project into ONE file: PDF, HTML, LaTeX, PlantUML, Markdown + Mermaid
    {
        namespace pe = ea::project_export;
        const fs::path dir = fs::temp_directory_path() / "onlyarchitect_project_export";
        fs::remove_all(dir);
        fs::create_directories(dir);
        ea::Repository proj;
        assert(proj.CreateRepository((dir / "Tienda.qea").string()));
        const int model = proj.GetModels().GetAt(0)->GetPackageID();
        auto ventas = proj.CreatePackage(model, "Ventas");
        assert(ventas);
        auto d1 = proj.CreateDiagram(ventas->GetPackageID(), "Pedido", ea::DiagramType::Logical);
        proj.CreateDiagram(ventas->GetPackageID(), "Cobro & envío", ea::DiagramType::Logical);
        proj.CreateDiagram(model, "Flujo", ea::DiagramType::Activity);
        ea::Element cls; cls.SetType(ea::ObjectType::Class); cls.SetName("Factura"); cls.SetPackageID(ventas->GetPackageID());
        auto el = proj.AddElement(cls);
        auto obj = std::make_shared<ea::DiagramObject>();
        obj->SetElementID(el->GetElementID()); obj->SetLeft(10); obj->SetTop(-10); obj->SetRight(190); obj->SetBottom(-110);
        proj.AddElementToDiagram(*d1, obj);
        assert(proj.SaveDiagram(*d1));

        const auto targets = pe::diagrams(proj.GetModels());
        assert(targets.size() == 3 && targets[0].title == "Flujo" && targets[1].packagePath.ends_with("/ Ventas"));

        const auto read = [](const fs::path& f) {
            std::ifstream in(f, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        };
        const auto run = [&](pe::Format format, const char* name) {
            int calls = 0;
            const auto r = ea::gui::exportProject(proj, {format, QString::fromStdString((dir / name).string())},
                                                  [&calls](int, int) { ++calls; return true; });
            assert(r.total == 3 && r.exported == 3 && r.failed.isEmpty() && r.written && calls == 3);
            assert(fs::is_regular_file(dir / name) && "exactly one file");
            return read(dir / name);
        };
        const std::string pdf = run(pe::Format::Pdf, "p.pdf");
        assert(pdf.starts_with("%PDF") && pdf.find("%%EOF") != std::string::npos);
        const std::string html = run(pe::Format::Html, "p.html");
        size_t svgs = 0;
        for (size_t at = html.find("<svg"); at != std::string::npos; at = html.find("<svg", at + 1)) ++svgs;
        assert(svgs == 3 && html.find("<?xml") == std::string::npos && html.find("Factura") != std::string::npos);
        assert(html.find("Cobro &amp; envío") != std::string::npos && html.find("href=\"#d") != std::string::npos);
        const std::string tex = run(pe::Format::TikZ, "p.tex");
        size_t pics = 0;
        for (size_t at = tex.find("\\begin{tikzpicture}"); at != std::string::npos; at = tex.find("\\begin{tikzpicture}", at + 1)) ++pics;
        assert(pics == 3 && tex.find("\\documentclass") == tex.rfind("\\documentclass") && "one document");
        assert(tex.find("Cobro \\& envío") != std::string::npos);
        assert(tex.find("\\begin{tikzpicture}[x=1pt,y=1pt]") != std::string::npos && "drawn by the canvas");
        if (const QString latex = QStandardPaths::findExecutable("pdflatex"); !latex.isEmpty()) {
            QProcess run; // the document must compile as written, within pdflatex's default memory
            run.setWorkingDirectory(QString::fromStdString(dir.string()));
            run.start(latex, {"-jobname=latex", "-interaction=nonstopmode", "-halt-on-error", "p.tex"});
            assert(run.waitForFinished(180000) && run.exitCode() == 0 && "the LaTeX export compiles");
            assert(fs::exists(dir / "latex.pdf"));
        }
        const std::string puml = run(pe::Format::PlantUml, "p.puml");
        size_t blocks = 0;
        for (size_t at = puml.find("@startuml"); at != std::string::npos; at = puml.find("@startuml", at + 1)) ++blocks;
        assert(blocks == 3);
        const std::string md = run(pe::Format::Mermaid, "p.md");
        size_t fences = 0;
        for (size_t at = md.find("```mermaid"); at != std::string::npos; at = md.find("```mermaid", at + 1)) ++fences;
        assert(fences == 3 && md.find("### Pedido") != std::string::npos && md.find("/ Ventas\n") != std::string::npos);

        // cancelling leaves no file, and keeps an older one intact
        const auto cancelled = ea::gui::exportProject(proj, {pe::Format::Pdf, QString::fromStdString((dir / "p.pdf").string())},
                                                      [](int, int) { return false; });
        assert(cancelled.cancelled && !cancelled.written && read(dir / "p.pdf") == pdf);
        proj.CloseFile();
        fs::remove_all(dir);
    }
    std::cout << "  ✓ Project export: one file (PDF, HTML, LaTeX, PlantUML, Mermaid), tree order, cancel keeps old file\n";

    // 6. Activity container detection, ExceptionHandler/InterruptFlow types, and initial zoom floor
    assert(ea::object_type_from_string("ExceptionHandler") == ea::ObjectType::ExceptionHandler);
    assert(ea::to_string(ea::ObjectType::ExceptionHandler) == "ExceptionHandler");
    assert(ea::connector_type_from_string("InterruptFlow") == ea::ConnectorType::InterruptFlow);
    assert(ea::to_string(ea::ConnectorType::InterruptFlow) == "InterruptFlow");

    const int leafActId = view->addElement(ea::ObjectType::Activity,
        "Muestra GUIConsultarEspaciosDisponibles con sus campos actividades", QPointF(100, 900));
    const int parentActId = view->addElement(ea::ObjectType::Activity,
        "Error de conexion a la base de datos", QPointF(400, 900));
    const int handlerId = view->addElement(ea::ObjectType::ExceptionHandler,
        "Muestra mensaje de error de conexión con la base de datos", QPointF(415, 925));
    auto* leafActItem = view->elementItem(leafActId);
    auto* parentActItem = view->elementItem(parentActId);
    auto* handlerItem = view->elementItem(handlerId);
    assert(leafActItem && parentActItem && handlerItem);
    leafActItem->applyGeometry({100, -900, 247, -998});      // 147x98 leaf Activity (no children)
    parentActItem->applyGeometry({400, -900, 580, -1040});   // 180x140 container Activity
    handlerItem->applyGeometry({415, -925, 550, -1000});     // 135x75 child inside parentAct
    view->saveDiagramLayout();
    view->reloadDiagram();
    leafActItem = view->elementItem(leafActId);
    parentActItem = view->elementItem(parentActId);
    assert(leafActItem && !leafActItem->isContainer() && "leaf 147x98 Activity must NOT be treated as a container");
    assert(parentActItem && parentActItem->isContainer() && "Activity containing ExceptionHandler MUST be a container");

    // Tall diagram initial zoom stays readable (>= 0.85) instead of shrinking to tiny 40%
    view->addElement(ea::ObjectType::Activity, "Bottom Step", QPointF(200, 2200));
    view->fitInitialView();
    assert(view->zoom() >= 0.84 && view->zoom() <= 1.01);
    std::cout << "  ✓ Activity container detection, ExceptionHandler/InterruptFlow, and readable initial zoom\n";
    } // Close MainWindow & SQLite handle before removing temp .qea (required on Windows)

    std::error_code ec;
    fs::remove(db, ec);
    std::cout << "==========================================\n";
    std::cout << " ALL CANVAS TESTS PASSED!\n";
    std::cout << "==========================================\n";
    return 0;
}
