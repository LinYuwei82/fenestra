// SQLite 可选后端：内存库建表、写入、查询与错误路径。
#include <cstdint>
#include <iostream>
#include <string>

#include "fns/kernel/database.h"

namespace {

int g_failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        ++g_failures;
    }
}

}  // namespace

int main() {
    using fns::kernel::Database;

    if (!Database::available()) {
        std::string error;
        const auto database = Database::open(":memory:", &error);
        check(database == nullptr, "disabled build must not open a database");
        check(!error.empty(), "disabled build must explain why open failed");
        if (g_failures == 0) {
            std::cout << "database backend disabled; graceful degradation verified\n";
        }
        return g_failures == 0 ? 0 : 1;
    }

    std::string error;
    auto database = Database::open(":memory:", &error);
    check(database != nullptr, "open :memory: failed: " + error);
    if (database == nullptr) {
        return 1;
    }

    check(database->execute("CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT, note TEXT)",
                            &error),
          "create table failed: " + error);
    check(database->execute("INSERT INTO items (name, note) VALUES ('alpha', NULL)", &error),
          "insert failed: " + error);
    check(database->last_insert_row_id() == 1, "unexpected rowid");
    check(database->execute("INSERT INTO items (name, note) VALUES ('beta', 'second')", &error),
          "second insert failed: " + error);

    const auto rows = database->query("SELECT name, note FROM items ORDER BY id", &error);
    check(rows.has_value(), "query failed: " + error);
    if (rows.has_value()) {
        check(rows->size() == 2, "expected two rows");
        if (rows->size() == 2) {
            check((*rows)[0][0].has_value() && *(*rows)[0][0] == "alpha", "first name mismatch");
            check(!(*rows)[0][1].has_value(), "NULL column must map to empty optional");
            check((*rows)[1][0].has_value() && *(*rows)[1][0] == "beta", "second name mismatch");
            check((*rows)[1][1].has_value() && *(*rows)[1][1] == "second", "second note mismatch");
        }
    }

    error.clear();
    check(!database->execute("INSERT INTO missing_table VALUES (1)", &error),
          "invalid SQL must fail");
    check(!error.empty(), "invalid SQL must report an error");

    if (g_failures == 0) {
        std::cout << "database backend verified\n";
    }
    return g_failures == 0 ? 0 : 1;
}
