// Times the core pipelines on a synthetic class model of N classes (default 400):
//   PlantUML import (which lays out its diagram) -> reopen -> layered/force layout -> SVG -> save -> XMI.
// "Every performance-related claim must be supported by data" (Pikus, The Art of Writing Efficient
// Programs, ch. 2): run it before and after touching a hot path, with the same N.
//
//   cmake -DONLYARCHITECT_BENCH=ON .. && make bench_pipeline && ./bench_pipeline 1000
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include "ea/diagram/DiagramLayout.hpp"
#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/puml/PumlImport.hpp"
#include "ea/repository/Repository.hpp"
#include "ea/xmi/Xmi.hpp"

namespace {

using Clock = std::chrono::steady_clock;

template <class F>
double elapsed_ms(F&& f) {
    const auto start = Clock::now();
    f();
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// N classes with features, a generalization tree (fan-out 3) and one association per class
std::string synthetic_model(int classes) {
    std::ostringstream p;
    p << "@startuml\n";
    for (int i = 0; i < classes; ++i) {
        p << "class C" << i << " {\n +a" << i << " : int\n +b : string\n +op" << i << "(x : int) : void\n}\n";
    }
    for (int i = 1; i < classes; ++i) {
        p << "C" << i << " --|> C" << (i - 1) / 3 << "\n";
        if (i > 5) p << "C" << i << " --> C" << (i * 7) % i << "\n";
    }
    p << "@enduml\n";
    return p.str();
}

} // namespace

int main(int argc, char** argv) {
    constexpr int DefaultClasses = 400;
    constexpr int SvgRepeats = 10;
    const int classes = argc > 1 ? std::atoi(argv[1]) : DefaultClasses;
    const std::string path = (std::filesystem::temp_directory_path() / "onlyarchitect_bench.qea").string();
    std::filesystem::remove(path);

    ea::Repository repo;
    if (!repo.CreateRepository(path)) {
        std::fprintf(stderr, "cannot create %s: %s\n", path.c_str(), repo.GetLastError().c_str());
        return 1;
    }
    const auto& first = repo.GetModels()[0];
    const int root = first ? first->GetPackageID() : repo.CreateModel("Bench")->GetPackageID();

    const std::string text = synthetic_model(classes);
    ea::puml::ImportResult imported;
    const double tImport = elapsed_ms([&] { imported = ea::puml::import_text(repo, root, text); });
    if (!imported.ok || imported.diagramIds.empty()) {
        std::fprintf(stderr, "import failed: %s\n", imported.error.c_str());
        return 1;
    }

    ea::Repository reopened;
    const double tOpen = elapsed_ms([&] { reopened.OpenFile(path); });
    auto diagram = reopened.GetDiagramByID(imported.diagramIds.front());
    const double tLayered = elapsed_ms([&] { ea::DiagramLayout::Layout(*diagram, reopened, ea::LayoutAlgorithm::Layered); });
    const double tForce = elapsed_ms([&] { ea::DiagramLayout::Layout(*diagram, reopened, ea::LayoutAlgorithm::ForceDirected); });
    ea::DiagramRenderer renderer;
    std::string svg;
    const double tSvg = elapsed_ms([&] {
        for (int k = 0; k < SvgRepeats; ++k) svg = renderer.RenderToSVG(*diagram, reopened);
    }) / SvgRepeats;
    const double tSave = elapsed_ms([&] { reopened.SaveDiagram(*diagram); });
    const auto pkg = reopened.GetPackageByID(imported.packageId);
    const double tXmi = elapsed_ms([&] { ea::xmi::export_package(reopened, *pkg); });

    std::printf("classes=%d elements=%zu relationships=%zu\n", classes, imported.elements, imported.relationships);
    std::printf("  import (incl. layout) %9.1f ms\n", tImport);
    std::printf("  open repository       %9.1f ms\n", tOpen);
    std::printf("  layered layout        %9.1f ms\n", tLayered);
    std::printf("  force layout          %9.1f ms\n", tForce);
    std::printf("  render SVG            %9.2f ms (%zu bytes)\n", tSvg, svg.size());
    std::printf("  save diagram          %9.1f ms\n", tSave);
    std::printf("  export XMI            %9.1f ms\n", tXmi);
    std::filesystem::remove(path);
    return 0;
}
