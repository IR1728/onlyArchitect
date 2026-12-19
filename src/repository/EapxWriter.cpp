#include "ea/repository/EapxWriter.hpp"
#include "ea/repository/SqliteHandle.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace fs = std::filesystem;

namespace ea {

namespace {

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

std::string wideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), len, nullptr, nullptr);
    return utf8;
}

fs::path utf8ToPath(const std::string& utf8) { return fs::path(utf8ToWide(utf8)); }
std::string pathToUtf8(const fs::path& p) { return wideToUtf8(p.wstring()); }

std::wstring win32QuoteArgW(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++backslashes; ++i; }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
        } else if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}
#else
fs::path utf8ToPath(const std::string& utf8) { return fs::path(utf8); }
std::string pathToUtf8(const fs::path& p) { return p.string(); }
#endif

fs::path executableDir() {
    std::error_code ec;
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {0};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) return fs::path(buf).parent_path();
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            return fs::weakly_canonical(fs::path(buf.c_str()), ec).parent_path();
        }
    }
#else
    fs::path exe_path = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && !exe_path.empty()) return exe_path.parent_path();
#endif
    return {};
}

struct ProcResult {
    std::string stdoutText;
    std::string stderrText;
    int exitCode{-1};
};

ProcResult runProcess(const std::string& exe, const std::vector<std::string>& args) {
    ProcResult res;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) return res;
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outWrite;
    si.hStdError = outWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    std::wstring cmdLine = win32QuoteArgW(utf8ToWide(exe));
    for (const auto& a : args) {
        cmdLine.push_back(L' ');
        cmdLine += win32QuoteArgW(utf8ToWide(a));
    }
    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(outWrite);
    if (!ok) {
        CloseHandle(outRead);
        return res;
    }

    std::array<char, 8192> buf;
    DWORD bytesRead = 0;
    while (ReadFile(outRead, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) && bytesRead > 0) {
        res.stdoutText.append(buf.data(), bytesRead);
    }
    CloseHandle(outRead);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    if (GetExitCodeProcess(pi.hProcess, &code)) res.exitCode = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
#else
    int outPipe[2], errPipe[2];
    if (pipe(outPipe) != 0) return res;
    if (pipe(errPipe) != 0) {
        close(outPipe[0]);
        close(outPipe[1]);
        return res;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        close(outPipe[0]); close(outPipe[1]);
        close(errPipe[0]); close(errPipe[1]);
        return res;
    }

    if (pid == 0) {
        close(outPipe[0]);
        close(errPipe[0]);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(errPipe[1], STDERR_FILENO);
        close(outPipe[1]);
        close(errPipe[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);

        execvp(exe.c_str(), argv.data());
        _exit(127);
    }

    close(outPipe[1]);
    close(errPipe[1]);
    std::array<char, 8192> buf;
    ssize_t n = 0;
    while ((n = read(outPipe[0], buf.data(), buf.size())) > 0) {
        res.stdoutText.append(buf.data(), static_cast<size_t>(n));
    }
    while ((n = read(errPipe[0], buf.data(), buf.size())) > 0) {
        res.stderrText.append(buf.data(), static_cast<size_t>(n));
    }
    close(outPipe[0]);
    close(errPipe[0]);

    int status = 0;
    if (waitpid(pid, &status, 0) > 0) {
        res.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    return res;
#endif
}

struct WriterInvocation {
    std::string exe;
    std::vector<std::string> prefixArgs;
    bool valid{false};
};

bool probeInvocation(const WriterInvocation& inv) {
    auto args = inv.prefixArgs;
    args.push_back("--version");
    const auto r = runProcess(inv.exe, args);
    return r.exitCode == 0 && r.stdoutText.find("eapx-writer") != std::string::npos;
}

WriterInvocation locateWriter() {
#ifdef _WIN32
    constexpr const char* kBinName = "eapx-writer.exe";
    constexpr const char* kCpSep = ";";
#else
    constexpr const char* kBinName = "eapx-writer";
    constexpr const char* kCpSep = ":";
#endif
    std::error_code ec;
    const fs::path exeDir = executableDir();

    // 1. Optional env override (useful in development & tests)
    if (const char* envBin = std::getenv("ONLYARCHITECT_EAPX_WRITER"); envBin && *envBin) {
        const fs::path p = utf8ToPath(envBin);
        if (fs::exists(p, ec)) {
            WriterInvocation inv{pathToUtf8(p), {}, true};
            if (probeInvocation(inv)) return inv;
        }
    }

    // 2. Native binary bundled directly beside executable (AppImage, .deb, .app, Windows Setup/Portable)
    std::vector<fs::path> nativeCandidates;
    if (!exeDir.empty()) {
        nativeCandidates.push_back(exeDir / kBinName);
        nativeCandidates.push_back(exeDir / "tools" / "eapx-writer" / "out" / kBinName);
        nativeCandidates.push_back(exeDir.parent_path() / "tools" / "eapx-writer" / "out" / kBinName);
    }
    nativeCandidates.push_back(fs::current_path(ec) / "tools" / "eapx-writer" / "out" / kBinName);

    for (const auto& cand : nativeCandidates) {
        if (!fs::exists(cand, ec)) continue;
        WriterInvocation inv{pathToUtf8(cand), {}, true};
        if (probeInvocation(inv)) return inv;
    }

    // 3. System PATH native binary
    {
        WriterInvocation inv{kBinName, {}, true};
        if (probeInvocation(inv)) return inv;
    }

    // 4. Dev fallback: Java + eapx-writer.jar + libs/
    std::vector<fs::path> jarDirs;
    if (const char* envDir = std::getenv("ONLYARCHITECT_EAPX_WRITER_DIR"); envDir && *envDir) {
        jarDirs.push_back(utf8ToPath(envDir));
    }
    if (!exeDir.empty()) {
        jarDirs.push_back(exeDir / "tools" / "eapx-writer" / "out");
        jarDirs.push_back(exeDir.parent_path() / "tools" / "eapx-writer" / "out");
    }
    jarDirs.push_back(fs::current_path(ec) / "tools" / "eapx-writer" / "out");

    for (const auto& dir : jarDirs) {
        const fs::path jarPath = dir / "eapx-writer.jar";
        const fs::path libsDir = dir / "libs";
        if (!fs::exists(jarPath, ec) || !fs::is_directory(libsDir, ec)) continue;
        std::string cp = pathToUtf8(jarPath);
        for (const auto& entry : fs::directory_iterator(libsDir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".jar") {
                cp += kCpSep;
                cp += pathToUtf8(entry.path());
            }
        }
        WriterInvocation inv{"java", {"-cp", cp, "EapxWriter"}, true};
        if (probeInvocation(inv)) return inv;
    }

    return {};
}

void writeJsonString(std::ostream& out, const std::string& s) {
    out.put('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out << buf;
                } else {
                    out.put(static_cast<char>(c));
                }
                break;
        }
    }
    out.put('"');
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::unordered_set<std::string> getExistingColumnsLower(sqlite3* db, const std::string& table) {
    std::unordered_set<std::string> cols;
    const std::string sql = "PRAGMA table_info(\"" + table + "\");";
    sqlite::Statement stmt(db, sql.c_str());
    if (!stmt) return cols;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const auto* name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        if (name) cols.insert(toLowerAscii(name));
    }
    return cols;
}

struct TableExportSpec {
    const char* name;
    std::vector<const char*> keys;
    std::vector<const char*> columns;
};

bool exportManifestJson(sqlite3* db, const fs::path& manifestPath, std::string& errOut) {
    static const std::vector<TableExportSpec> kSpecs = {
        {
            "t_package",
            {"Package_ID"},
            {"Package_ID", "Parent_ID", "Name", "Notes", "ea_guid", "Version", "UMLVersion",
             "IsControlled", "Protected", "UseDTD", "LogXML"}
        },
        {
            "t_object",
            {"Object_ID"},
            {"Object_ID", "Package_ID", "ParentID", "Object_Type", "Name", "Stereotype", "Note",
             "Status", "Author", "Version", "Complexity", "GenType", "GenFile", "Classifier",
             "ea_guid", "Abstract", "NType", "Alias", "IsRoot", "IsLeaf", "IsSpec", "IsActive",
             "PDATA1", "PDATA2", "PDATA3", "PDATA4", "PDATA5"}
        },
        {
            "t_attribute",
            {"ID"},
            {"ID", "Object_ID", "Name", "Scope", "Type", "Default", "Notes", "Pos", "ea_guid",
             "IsStatic", "Const", "LowerBound", "UpperBound"}
        },
        {
            "t_operation",
            {"OperationID"},
            {"OperationID", "Object_ID", "Name", "Scope", "Type", "Notes", "Pos", "ea_guid",
             "IsStatic", "Abstract", "Const", "Pure", "IsRoot", "IsLeaf", "IsQuery"}
        },
        {
            "t_operationparams",
            {"OperationID", "Name"},
            {"OperationID", "Name", "Type", "Default", "Kind", "Pos", "ea_guid"}
        },
        {
            "t_connector",
            {"Connector_ID"},
            {"Connector_ID", "Name", "Connector_Type", "SubType", "Stereotype",
             "Start_Object_ID", "End_Object_ID", "SourceRole", "DestRole", "SourceCard", "DestCard",
             "Direction", "Notes", "ea_guid", "SeqNo", "PtStartY", "PtEndY", "DiagramID",
             "PDATA1", "PDATA2", "PDATA3", "PDATA4", "PDATA5",
             "SourceIsNavigable", "DestIsNavigable", "IsRoot", "IsLeaf", "IsSpec", "IsSignal", "IsStimulus"}
        },
        {
            "t_diagram",
            {"Diagram_ID"},
            {"Diagram_ID", "Package_ID", "ParentID", "Diagram_Type", "Name", "Version", "Author",
             "Notes", "Stereotype", "cx", "cy", "Scale", "ea_guid",
             "AttPub", "AttPri", "AttPro", "ShowForeign", "ShowBorder", "ShowPackageContents", "Locked"}
        },
        {
            "t_diagramobjects",
            {"Diagram_ID", "Object_ID"},
            {"Diagram_ID", "Object_ID", "RectLeft", "RectTop", "RectRight", "RectBottom", "Sequence", "ObjectStyle"}
        },
        {
            "t_diagramlinks",
            {"DiagramID", "ConnectorID"},
            {"DiagramID", "ConnectorID", "Geometry", "Style", "Hidden", "Path"}
        },
    };

    std::ofstream out(manifestPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        errOut = "No se pudo crear el manifiesto temporal de sincronización.";
        return false;
    }

    out << "{\"tables\":[";
    bool firstTable = true;

    for (const auto& spec : kSpecs) {
        const auto existingCols = getExistingColumnsLower(db, spec.name);
        if (existingCols.empty()) continue;

        bool allKeysPresent = true;
        for (const char* k : spec.keys) {
            if (!existingCols.count(toLowerAscii(k))) {
                allKeysPresent = false;
                break;
            }
        }
        if (!allKeysPresent) continue;

        std::vector<std::string> selectCols;
        for (const char* c : spec.columns) {
            if (existingCols.count(toLowerAscii(c))) selectCols.emplace_back(c);
        }
        if (selectCols.empty()) continue;

        std::string sql = "SELECT ";
        for (size_t i = 0; i < selectCols.size(); ++i) {
            if (i > 0) sql += ", ";
            sql += "[" + selectCols[i] + "]";
        }
        sql += " FROM [" + std::string(spec.name) + "];";

        sqlite::Statement stmt(db, sql.c_str());
        if (!stmt) {
            errOut = std::string("Error leyendo tabla ") + spec.name + ": " + sqlite3_errmsg(db);
            return false;
        }

        if (!firstTable) out << ",";
        firstTable = false;

        out << "{\"name\":";
        writeJsonString(out, spec.name);
        out << ",\"keys\":[";
        for (size_t i = 0; i < spec.keys.size(); ++i) {
            if (i > 0) out << ",";
            writeJsonString(out, spec.keys[i]);
        }
        out << "],\"rows\":[";

        bool firstRow = true;
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!firstRow) out << ",";
            firstRow = false;
            out << "{";
            for (size_t i = 0; i < selectCols.size(); ++i) {
                if (i > 0) out << ",";
                writeJsonString(out, selectCols[i]);
                out << ":";
                const int colIdx = static_cast<int>(i);
                const int colType = sqlite3_column_type(stmt, colIdx);
                if (colType == SQLITE_NULL) {
                    out << "null";
                } else if (colType == SQLITE_INTEGER) {
                    out << sqlite3_column_int64(stmt, colIdx);
                } else if (colType == SQLITE_FLOAT) {
                    out << sqlite3_column_double(stmt, colIdx);
                } else {
                    const auto* txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, colIdx));
                    const int len = sqlite3_column_bytes(stmt, colIdx);
                    writeJsonString(out, txt ? std::string(txt, static_cast<size_t>(len)) : std::string{});
                }
            }
            out << "}";
        }
        out << "]}";
    }

    out << "]}\n";
    out.flush();
    if (!out.good()) {
        errOut = "Error escribiendo el manifiesto temporal JSON.";
        return false;
    }
    return true;
}

} // namespace

bool EapxWriter::IsAvailable() {
    return locateWriter().valid;
}

EapxWriter::SaveResult EapxWriter::SyncSqliteToEapx(const std::string& sqliteQeaPath,
                                                    const std::string& targetEapxPath) {
    SaveResult res;
    std::error_code ec;

    const fs::path srcQea = utf8ToPath(sqliteQeaPath);
    const fs::path dstEapx = utf8ToPath(targetEapxPath);

    if (!fs::exists(srcQea, ec)) {
        res.error = "No se encontró la base de trabajo SQLite: " + sqliteQeaPath;
        return res;
    }
    if (!fs::exists(dstEapx, ec)) {
        res.error = "No se encontró el archivo .eapx original: " + targetEapxPath;
        return res;
    }

    const WriterInvocation inv = locateWriter();
    if (!inv.valid) {
        res.error = "No se encontró el motor nativo 'eapx-writer' para escribir archivos MS Access (.eapx).";
        return res;
    }

    sqlite::Database db = sqlite::open_database(sqliteQeaPath.c_str(), SQLITE_OPEN_READONLY);
    if (!db) {
        res.error = "No se pudo abrir la base de trabajo SQLite para exportar cambios.";
        return res;
    }

    const auto stamp = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path tempDir = fs::temp_directory_path(ec) / "onlyarchitect_eapx_sync";
    fs::create_directories(tempDir, ec);

    const fs::path manifestPath = tempDir / ("manifest_" + stamp + ".json");
    const std::string baseName = pathToUtf8(dstEapx.filename());
    const fs::path stagedEapx = dstEapx.parent_path() /
        utf8ToPath((baseName.empty() ? std::string("saving") : baseName) + ".saving." + stamp + ".tmp");

    struct Cleanup {
        fs::path a, b;
        ~Cleanup() {
            std::error_code rmEc;
            if (!a.empty()) fs::remove(a, rmEc);
            if (!b.empty()) fs::remove(b, rmEc);
        }
    } cleanup{manifestPath, stagedEapx};

    if (!exportManifestJson(db.get(), manifestPath, res.error)) {
        return res;
    }
    db.reset();

    // Stage a copy of the original .eapx so an interrupted write can NEVER corrupt the user's file.
    fs::copy_file(dstEapx, stagedEapx, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        res.error = "No se pudo crear copia temporal en la carpeta del .eapx (" + ec.message() + ").";
        return res;
    }

    std::vector<std::string> args = inv.prefixArgs;
    args.push_back(pathToUtf8(stagedEapx));
    args.push_back(pathToUtf8(manifestPath));

    const ProcResult pr = runProcess(inv.exe, args);
    if (pr.exitCode != 0) {
        res.error = "eapx-writer falló al escribir el .eapx (código " + std::to_string(pr.exitCode) + "): " +
                    (!pr.stderrText.empty() ? pr.stderrText : pr.stdoutText);
        return res;
    }

    if (!fs::exists(stagedEapx, ec) || fs::file_size(stagedEapx, ec) < 4096) {
        res.error = "El archivo .eapx temporal generado parece inválido o vacío; se abortó el guardado por seguridad.";
        return res;
    }

    // Create/refresh automatic safety backup `<file>.eapx.bak`
    const fs::path backupPath = utf8ToPath(targetEapxPath + ".bak");
    fs::copy_file(dstEapx, backupPath, fs::copy_options::overwrite_existing, ec);
    if (!ec) {
        res.backupPath = pathToUtf8(backupPath);
    }

    // Replace original .eapx atomically (same directory => atomic rename on POSIX, overwrite fallback on Windows)
    ec.clear();
    fs::rename(stagedEapx, dstEapx, ec);
    if (ec) {
        ec.clear();
        fs::copy_file(stagedEapx, dstEapx, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            res.error = "No se pudo reemplazar el archivo .eapx original (" + ec.message() +
                        "). Verifica que Enterprise Architect no lo tenga abierto en este momento.";
            return res;
        }
    }
    cleanup.b.clear(); // already moved/replaced

    // Keep cached .qea mtime >= updated .eapx mtime so reopening doesn't think cache is stale
    std::error_code timeEc;
    const auto nowFt = fs::file_time_type::clock::now();
    fs::last_write_time(srcQea, nowFt, timeEc);

    res.ok = true;
    res.summary = pr.stdoutText;
    while (!res.summary.empty() && (res.summary.back() == '\n' || res.summary.back() == '\r')) {
        res.summary.pop_back();
    }
    return res;
}

} // namespace ea
