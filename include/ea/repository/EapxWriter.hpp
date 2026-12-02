#pragma once

#include <string>

namespace ea {

/**
 * Clean-room round-trip synchronizer from an edited SQLite working copy (.qea)
 * back into an existing user-owned MS Access Enterprise Architect repository (.eapx/.eap).
 *
 * Uses the bundled standalone native `eapx-writer` helper (Apache-2.0 Jackcess)
 * and always stages to a temporary copy + creates a `.bak` backup before atomic swap.
 */
class EapxWriter {
public:
    struct SaveResult {
        bool ok{false};
        std::string error;
        std::string backupPath;
        std::string summary;
    };

    /// Returns true if `eapx-writer` (native binary or dev JAR fallback) is available.
    static bool IsAvailable();

    /// Surgically syncs UML model tables from `sqliteQeaPath` back into `targetEapxPath`.
    static SaveResult SyncSqliteToEapx(const std::string& sqliteQeaPath,
                                       const std::string& targetEapxPath);
};

} // namespace ea
