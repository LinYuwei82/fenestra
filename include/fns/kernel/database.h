#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 查询结果中的一行：按列序返回，SQL NULL 用空 optional 表示。
using DatabaseRow = std::vector<std::optional<std::string>>;

// SQLite 是可选依赖：FENESTRA_ENABLE_SQLITE=OFF 或配置期未找到 SQLite3 时，
// available() 返回 false，open() 返回 nullptr 并在 error 中说明原因。
class Database {
   public:
    static bool available() noexcept;

    // 打开数据库文件；":memory:" 表示内存库。
    static std::unique_ptr<Database> open(std::string_view path, std::string* error = nullptr);

    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // 执行不返回结果集的语句（建表、写入等）。
    bool execute(std::string_view sql, std::string* error = nullptr);

    // 执行查询；失败返回空 optional 并写入 error。
    std::optional<std::vector<DatabaseRow>> query(std::string_view sql,
                                                  std::string* error = nullptr);

    // 最近一次插入的 rowid。
    std::int64_t last_insert_row_id() const noexcept;

   private:
    struct Impl;
    explicit Database(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
