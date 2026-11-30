#ifdef NDEBUG
#undef NDEBUG
#endif
// TikZ/LaTeX backend: colours, escaping, number format and the emitted LaTeX (core only, no Qt)
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/repository/Repository.hpp"
#include "ea/tikz/TikzDocument.hpp"

using namespace ea::tikz;

static bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

static void testColorParsing() {
    const Color c = Color::FromHex("#1a2B3c");
    assert(c.r == 0x1a && c.g == 0x2b && c.b == 0x3c);
    assert(c.ToHex() == "1A2B3C");
    assert((Color::FromHex("FF0000") == Color{255, 0, 0}));

    bool threw = false;
    try { Color::FromHex("#12345"); } catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    threw = false;
    try { Color::FromHex("#GG0000"); } catch (const std::invalid_argument&) { threw = true; }
    assert(threw);
    std::cout << "  color parsing ok\n";
}

static void testNumberFormat() {
    assert(Document::FormatNumber(12.0) == "12");
    assert(Document::FormatNumber(3.14159) == "3.1416");
    assert(Document::FormatNumber(0.5) == "0.5");
    assert(Document::FormatNumber(-0.00001) == "0");
    assert(Document::FormatNumber(-2.25) == "-2.25");
    std::cout << "  number format ok\n";
}

static void testLatexEscaping() {
    assert(Document::EscapeLatex("50% & $x_1$ #1") == "50\\% \\& \\$x\\_1\\$ \\#1");
    assert(Document::EscapeLatex("{a}") == "\\{a\\}");
    assert(Document::EscapeLatex("a\\b") == "a\\textbackslash{}b");
    std::cout << "  latex escaping ok\n";
}

static void testRectangleFragment() {
    Document doc;
    Style style;
    style.stroke = Color::FromHex("#000000");
    style.fill = Color::FromHex("#FF0000");
    style.thickness = 2.0;
    doc.Rectangle({10, 20}, 30, 40, style);

    const std::string out = doc.Render();
    assert(contains(out, "\\definecolor{eaA}{HTML}{000000}"));
    assert(contains(out, "\\definecolor{eaB}{HTML}{FF0000}"));
    assert(contains(out, "\\begin{tikzpicture}[yscale=-1]"));
    assert(contains(out, "\\draw[draw=eaA,fill=eaB,line width=2pt] (10pt,20pt) rectangle (40pt,60pt);"));
    assert(contains(out, "\\end{tikzpicture}%"));
    assert(!contains(out, "\\documentclass"));
    std::cout << "  rectangle fragment ok\n";
}

static void testSameColourDefinedOnce() {
    Document doc;
    Style style;
    style.stroke = Color::FromHex("#00FF00");
    doc.Line({0, 0}, {5, 5}, style);
    doc.Line({5, 5}, {9, 1}, style);

    const std::string out = doc.Render();
    const auto first = out.find("\\definecolor");
    assert(first != std::string::npos);
    assert(out.find("\\definecolor", first + 1) == std::string::npos);
    assert(contains(out, "\\draw[draw=eaA,line width=1pt] (0pt,0pt) -- (5pt,5pt);"));
    std::cout << "  shared colour defined once ok\n";
}

static void testNoStrokeAndDash() {
    Document doc;
    Style style;
    style.fill = Color::FromHex("#0000FF");
    style.dash = "on 3pt off 2pt";
    doc.Ellipse({50, 50}, 10, 5, style);

    const std::string out = doc.Render();
    assert(contains(out, "\\draw[draw=none,fill=eaA,line width=1pt,dash pattern=on 3pt off 2pt] "
                         "(50pt,50pt) ellipse (10pt and 5pt);"));
    std::cout << "  no-stroke and dash ok\n";
}

static void testRoundedAndPolyline() {
    Document doc;
    Style style;
    style.stroke = Color::FromHex("#111111");
    doc.RoundedRectangle({0, 0}, 20, 10, 3, style);
    doc.Polyline({{0, 0}, {10, 0}, {5, 8}}, style, true);
    doc.Polyline({{0, 0}, {10, 0}, {5, 8}}, style, false);

    const std::string out = doc.Render();
    assert(contains(out, "rounded corners=3pt] (0pt,0pt) rectangle (20pt,10pt);"));
    assert(contains(out, "\\draw[draw=eaA,line width=1pt] (0pt,0pt) -- (10pt,0pt) -- (5pt,8pt) -- cycle;"));
    assert(contains(out, "\\draw[draw=eaA,line width=1pt] (0pt,0pt) -- (10pt,0pt) -- (5pt,8pt);"));
    std::cout << "  rounded rectangle and polyline ok\n";
}

static void testArrows() {
    Document doc;
    Style style;
    style.stroke = Color::FromHex("#EBCB8B");
    style.arrowStart = "{Diamond}";
    style.arrowEnd = "{Stealth}";
    doc.Line({0, 0}, {10, 0}, style);

    Style onlyEnd;
    onlyEnd.stroke = Color::FromHex("#EBCB8B");
    onlyEnd.arrowEnd = "{Stealth}";
    doc.Line({0, 0}, {0, 10}, onlyEnd);

    const std::string out = doc.Render();
    assert(contains(out, "\\draw[draw=eaA,line width=1pt,arrows={{Diamond}-{Stealth}}] (0pt,0pt) -- (10pt,0pt);"));
    assert(contains(out, "arrows={-{Stealth}}] (0pt,0pt) -- (0pt,10pt);"));
    std::cout << "  arrow tips ok\n";
}

static void testTextFormatting() {
    Document doc;
    doc.Text({4, 6}, "Hola_mundo 100%", std::nullopt, TextFormat{true, true, false, false});
    doc.Text({0, 0}, "rojo", Color::FromHex("#FF0000"));

    const std::string out = doc.Render();
    // Wrapping order in Text(): underline, then italic, then bold outermost
    assert(contains(out, "\\node[below right,inner sep=0] at (4pt,6pt) "
                         "{\\textbf{\\textit{Hola\\_mundo 100\\%}}};"));
    assert(contains(out, "\\node[below right,inner sep=0,color=eaA] at (0pt,0pt) {rojo};"));
    std::cout << "  text formatting ok\n";
}

static void testTextAnchorsAndMonospace() {
    Document doc;
    doc.Text({1, 2}, "x", std::nullopt, TextFormat{false, false, false, true}, Anchor::Center);
    doc.Text({3, 4}, "y", std::nullopt, TextFormat{}, Anchor::North);

    const std::string out = doc.Render();
    assert(contains(out, "\\node[anchor=center,inner sep=0] at (1pt,2pt) {\\texttt{x}};"));
    assert(contains(out, "\\node[below,inner sep=0] at (3pt,4pt) {y};"));
    std::cout << "  anchors and monospace ok\n";
}

static void testMultilineText() {
    Document doc;
    doc.Text({0, 0}, "linea uno\nlinea_dos", std::nullopt, TextFormat{true, false, false, false});

    const std::string out = doc.Render();
    // Multi-line text is stacked with \shortstack, not with a bare \\ inside \node
    assert(contains(out, "{\\shortstack[l]{\\textbf{linea uno}\\\\\\textbf{linea\\_dos}}};"));
    assert(!contains(out, "\\\\ "));
    std::cout << "  multiline text ok\n";
}

static void testStandaloneAndScale() {
    Document doc;
    doc.Rectangle({0, 0}, 1, 1, Style{});
    const std::string out = doc.Render(Output::Standalone, 0.5);

    assert(contains(out, "\\documentclass[tikz]{standalone}"));
    assert(contains(out, "\\usetikzlibrary{arrows.meta}"));
    assert(contains(out, "\\begin{document}"));
    assert(contains(out, "\\scalebox{0.5}{%"));
    assert(contains(out, "\\end{document}"));
    std::cout << "  standalone and scale ok\n";
}

// End to end: a model diagram rendered by DiagramRenderer::RenderToTikZ
static void testDiagramRendering() {
    namespace fs = std::filesystem;
    const fs::path src = fs::temp_directory_path() / "onlyarchitect_test_tikz.qea";
    const fs::path out = fs::temp_directory_path() / "onlyarchitect_test_tikz.tex";
    fs::remove(src);
    fs::remove(out);

    ea::Repository repo;
    assert(repo.CreateRepository(src.string()));
    const int root = repo.GetModels().GetAt(0)->GetPackageID();
    auto pkg = repo.CreatePackage(root, "Dominio");

    ea::Element cuenta;
    cuenta.SetType(ea::ObjectType::Class);
    cuenta.SetName("Cuenta");
    cuenta.SetPackageID(pkg->GetPackageID());
    auto account = repo.AddElement(cuenta);
    account->GetAttributes().AddNew("saldo", "Money");

    ea::Element ahorro;
    ahorro.SetType(ea::ObjectType::Class);
    ahorro.SetName("Ahorro");
    ahorro.SetPackageID(pkg->GetPackageID());
    auto savings = repo.AddElement(ahorro);

    ea::Connector gen;
    gen.SetType(ea::ConnectorType::Generalization);
    gen.SetClientID(savings->GetElementID());
    gen.SetSupplierID(account->GetElementID());
    auto generalization = repo.AddConnector(gen);

    auto diagram = repo.CreateDiagram(pkg->GetPackageID(), "Clases", ea::DiagramType::Logical);
    assert(diagram);
    for (auto [element, x] : {std::pair{account, 100}, std::pair{savings, 400}}) {
        auto obj = std::make_shared<ea::DiagramObject>();
        obj->SetDiagramID(diagram->GetDiagramID());
        obj->SetElementID(element->GetElementID());
        obj->SetLeft(x);
        obj->SetRight(x + 170);
        obj->SetTop(-80);
        obj->SetBottom(-180);
        assert(repo.AddElementToDiagram(*diagram, obj));
    }
    auto link = std::make_shared<ea::DiagramLink>();
    link->SetDiagramID(diagram->GetDiagramID());
    link->SetConnectorID(generalization->GetConnectorID());
    assert(repo.AddConnectorToDiagram(*diagram, link));

    const std::string tex = ea::DiagramRenderer().RenderToTikZ(*diagram, repo);
    assert(contains(tex, "\\documentclass[tikz]{standalone}"));
    assert(contains(tex, "\\usetikzlibrary{arrows.meta}"));
    // Dark canvas background drawn first, so the light Nord text stays readable on paper
    const auto background = tex.find("\\draw[draw=none,fill=");
    assert(background != std::string::npos && background < tex.find("\\textbf{Cuenta}"));
    assert(contains(tex, "{1E222A}"));
    assert(contains(tex, "\\textbf{Cuenta}"));
    assert(contains(tex, "\\textbf{Ahorro}"));
    assert(contains(tex, "\\texttt{saldo : Money}"));
    assert(contains(tex, "arrows={-{Triangle[open]}}"));
    assert(contains(tex, "\\end{document}"));

    assert(ea::DiagramRenderer().RenderToTikZFile(*diagram, repo, out.string()));
    std::ifstream written(out);
    const std::string onDisk((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    assert(onDisk == tex);
    std::cout << "  diagram rendering ok\n";
}

int main() {
    std::cout << "test_tikz\n";
    testColorParsing();
    testNumberFormat();
    testLatexEscaping();
    testRectangleFragment();
    testSameColourDefinedOnce();
    testNoStrokeAndDash();
    testRoundedAndPolyline();
    testArrows();
    testTextFormatting();
    testTextAnchorsAndMonospace();
    testMultilineText();
    testStandaloneAndScale();
    testDiagramRendering();
    std::cout << "All TikZ tests passed.\n";
    return 0;
}
