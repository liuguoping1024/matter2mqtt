#include "NodeRegistry.h"

#include "common/Log.h"

#include <sqlite3.h>
#include <sys/stat.h>

namespace m2m {

namespace {

constexpr char kCreateTable[] = "CREATE TABLE IF NOT EXISTS nodes ("
                                "fabric_index INTEGER NOT NULL,"
                                "node_id INTEGER NOT NULL,"
                                "PRIMARY KEY (fabric_index, node_id))";

constexpr char kCreateSettings[] = "CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL)";

// sqlite 的 INTEGER 是有符号 64 位;node id 按位存取,读写一致即可。
bool Execute(sqlite3 * database, const char * sql, uint8_t fabricIndex, uint64_t node)
{
    sqlite3_stmt * statement = nullptr;
    bool ok                  = sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) == SQLITE_OK;
    if (ok)
    {
        sqlite3_bind_int(statement, 1, fabricIndex);
        sqlite3_bind_int64(statement, 2, static_cast<sqlite3_int64>(node));
        ok = sqlite3_step(statement) == SQLITE_DONE;
    }
    if (!ok)
    {
        Log(LogLevel::kError, "device database: %s", sqlite3_errmsg(database));
    }
    sqlite3_finalize(statement);
    return ok;
}

} // namespace

NodeRegistry::~NodeRegistry()
{
    sqlite3_close(mDatabase);
}

bool NodeRegistry::Open(const std::string & path)
{
    if (sqlite3_open_v2(path.c_str(), &mDatabase, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK ||
        sqlite3_exec(mDatabase, kCreateTable, nullptr, nullptr, nullptr) != SQLITE_OK ||
        sqlite3_exec(mDatabase, kCreateSettings, nullptr, nullptr, nullptr) != SQLITE_OK)
    {
        Log(LogLevel::kError, "cannot open device database %s: %s", path.c_str(), sqlite3_errmsg(mDatabase));
        return false;
    }
    // 里面有 Wi-Fi 密码。sqlite 按 umask 建文件,这里收紧。
    if (chmod(path.c_str(), S_IRUSR | S_IWUSR) != 0)
    {
        Log(LogLevel::kWarning, "cannot restrict permissions of %s", path.c_str());
    }
    return true;
}

bool NodeRegistry::Add(uint8_t fabricIndex, uint64_t node)
{
    return Execute(mDatabase, "INSERT OR IGNORE INTO nodes (fabric_index, node_id) VALUES (?1, ?2)", fabricIndex, node);
}

bool NodeRegistry::Remove(uint8_t fabricIndex, uint64_t node)
{
    return Execute(mDatabase, "DELETE FROM nodes WHERE fabric_index = ?1 AND node_id = ?2", fabricIndex, node);
}

bool NodeRegistry::List(uint8_t fabricIndex, std::vector<uint64_t> & nodes)
{
    sqlite3_stmt * statement = nullptr;
    if (sqlite3_prepare_v2(mDatabase, "SELECT node_id FROM nodes WHERE fabric_index = ?1 ORDER BY node_id", -1, &statement,
                           nullptr) != SQLITE_OK)
    {
        Log(LogLevel::kError, "device database: %s", sqlite3_errmsg(mDatabase));
        return false;
    }
    sqlite3_bind_int(statement, 1, fabricIndex);
    while (sqlite3_step(statement) == SQLITE_ROW)
    {
        nodes.push_back(static_cast<uint64_t>(sqlite3_column_int64(statement, 0)));
    }
    sqlite3_finalize(statement);
    return true;
}

std::string NodeRegistry::GetSetting(const std::string & key) const
{
    std::string value;
    sqlite3_stmt * statement = nullptr;
    if (sqlite3_prepare_v2(mDatabase, "SELECT value FROM settings WHERE key = ?1", -1, &statement, nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(statement, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(statement) == SQLITE_ROW)
        {
            const unsigned char * text = sqlite3_column_text(statement, 0);
            if (text != nullptr)
            {
                value = reinterpret_cast<const char *>(text);
            }
        }
    }
    sqlite3_finalize(statement);
    return value;
}

bool NodeRegistry::SetSetting(const std::string & key, const std::string & value)
{
    sqlite3_stmt * statement = nullptr;
    bool ok = sqlite3_prepare_v2(mDatabase, "INSERT OR REPLACE INTO settings (key, value) VALUES (?1, ?2)", -1, &statement, nullptr) == SQLITE_OK;
    if (ok)
    {
        sqlite3_bind_text(statement, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 2, value.c_str(), -1, SQLITE_TRANSIENT);
        ok = sqlite3_step(statement) == SQLITE_DONE;
    }
    if (!ok)
    {
        Log(LogLevel::kError, "device database: %s", sqlite3_errmsg(mDatabase));
    }
    sqlite3_finalize(statement);
    return ok;
}

} // namespace m2m
