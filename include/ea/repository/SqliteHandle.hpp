#pragma once

// RAII owners for the SQLite C handles. A connection or prepared statement is released when its
// owner goes out of scope, on every return path and when an exception unwinds the stack, so no
// caller has to pair sqlite3_open/sqlite3_close or sqlite3_prepare_v2/sqlite3_finalize by hand.

#include <memory>
#include <sqlite3.h>

namespace ea::sqlite {

struct DatabaseCloser {
    void operator()(sqlite3* db) const noexcept { sqlite3_close(db); }
};

struct StatementFinalizer {
    void operator()(sqlite3_stmt* stmt) const noexcept { sqlite3_finalize(stmt); }
};

// Exclusive owner of an open connection (move-only, null when closed)
using Database = std::unique_ptr<sqlite3, DatabaseCloser>;

// Opens `path`; null on failure. sqlite3_open_v2 allocates a handle even when it fails, and that
// handle is released here too.
[[nodiscard]] inline Database open_database(const char* path,
                                            int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) noexcept {
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(path, &raw, flags, nullptr);
    Database db{raw};
    if (rc != SQLITE_OK) db.reset();
    return db;
}

// Exclusive owner of a prepared statement (move-only). Converts implicitly to sqlite3_stmt* so it
// is passed straight to sqlite3_bind_* / sqlite3_step / sqlite3_column_*; null when the SQL did
// not compile, so `if (!stmt)` tests for that.
class Statement {
public:
    Statement() noexcept = default;

    Statement(sqlite3* db, const char* sql) noexcept {
        sqlite3_stmt* raw = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) == SQLITE_OK) m_stmt.reset(raw);
        else sqlite3_finalize(raw); // a failed prepare leaves null; finalize(null) is a no-op
    }

    operator sqlite3_stmt*() const noexcept { return m_stmt.get(); } // NOLINT(google-explicit-constructor)

private:
    std::unique_ptr<sqlite3_stmt, StatementFinalizer> m_stmt;
};

} // namespace ea::sqlite
