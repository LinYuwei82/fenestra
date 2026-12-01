#include "fns/kernel/database.h"

#if defined(FENESTRA_HAS_SQLITE)
#include <sqlite3.h>
#endif

#include <utility>

namespace fns::kernel {
namespace {

void set_error(std::string* error, std::string_view detail) {
    if (error != nullptr) {
        *error = std::string(detail);
    }
}

}  // namespace

struct Database::Impl {
#if defined(FENESTRA_HAS_SQLITE)
    sqlite3* handle = nullptr;

    ~Impl() {
        if (handle != nullptr) {
            sqlite3_close(handle);
        }
    }
#endif
};

Database::Database(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Database::~Database() = default;

bool Database::available() noexcept {
#if defined(FENESTRA_HAS_SQLITE)
    return true;
#else
    return false;
#endif
}

std::unique_ptr<Database> Database::open(std::string_view path, std::string* error) {
#if defined(FENESTRA_HAS_SQLITE)
    sqlite3* handle = nullptr;
    const std::string location(path);
    const int status = sqlite3_open_v2(location.c_str(), &handle,
                                       SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (status != SQLITE_OK) {
        set_error(error, handle != nullptr ? sqlite3_errmsg(handle) : "cannot open database");
        if (handle != nullptr) {
            sqlite3_close(handle);
        }
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    impl->handle = handle;
    return std::unique_ptr<Database>(new Database(std::move(impl)));
#else
    (void)path;
    set_error(error, "SQLite support is disabled at build time (FENESTRA_ENABLE_SQLITE=OFF)");
    return nullptr;
#endif
}

bool Database::execute(std::string_view sql, std::string* error) {
#if defined(FENESTRA_HAS_SQLITE)
    char* message = nullptr;
    const std::string statement(sql);
    const int status = sqlite3_exec(impl_->handle, statement.c_str(), nullptr, nullptr, &message);
    if (status != SQLITE_OK) {
        set_error(error, message != nullptr ? message : sqlite3_errmsg(impl_->handle));
        if (message != nullptr) {
            sqlite3_free(message);
        }
        return false;
    }
    return true;
#else
    (void)sql;
    set_error(error, "SQLite support is disabled at build time");
    return false;
#endif
}

std::optional<std::vector<DatabaseRow>> Database::query(std::string_view sql, std::string* error) {
#if defined(FENESTRA_HAS_SQLITE)
    const std::string statement(sql);
    sqlite3_stmt* handle = nullptr;
    if (sqlite3_prepare_v2(impl_->handle, statement.c_str(), -1, &handle, nullptr) != SQLITE_OK) {
        set_error(error, sqlite3_errmsg(impl_->handle));
        return std::nullopt;
    }

    std::vector<DatabaseRow> rows;
    int status = SQLITE_ROW;
    while (status == SQLITE_ROW) {
        status = sqlite3_step(handle);
        if (status != SQLITE_ROW) {
            break;
        }
        const int columns = sqlite3_column_count(handle);
        DatabaseRow row;
        row.reserve(static_cast<std::size_t>(columns));
        for (int column = 0; column < columns; ++column) {
            if (sqlite3_column_type(handle, column) == SQLITE_NULL) {
                row.emplace_back(std::nullopt);
                continue;
            }
            const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(handle, column));
            row.emplace_back(text != nullptr ? std::string(text) : std::string());
        }
        rows.push_back(std::move(row));
    }

    if (status != SQLITE_DONE) {
        set_error(error, sqlite3_errmsg(impl_->handle));
        sqlite3_finalize(handle);
        return std::nullopt;
    }
    sqlite3_finalize(handle);
    return rows;
#else
    (void)sql;
    set_error(error, "SQLite support is disabled at build time");
    return std::nullopt;
#endif
}

std::int64_t Database::last_insert_row_id() const noexcept {
#if defined(FENESTRA_HAS_SQLITE)
    return static_cast<std::int64_t>(sqlite3_last_insert_rowid(impl_->handle));
#else
    return 0;
#endif
}

}  // namespace fns::kernel
