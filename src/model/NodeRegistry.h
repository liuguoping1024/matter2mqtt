#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct sqlite3;

namespace m2m {

// 已配网设备清单。主键 (fabric_index, node_id),第一版单 Fabric,库表预留。
class NodeRegistry
{
public:
    ~NodeRegistry();

    bool Open(const std::string & path);
    bool Add(uint8_t fabricIndex, uint64_t node);
    bool Remove(uint8_t fabricIndex, uint64_t node);
    bool List(uint8_t fabricIndex, std::vector<uint64_t> & nodes);

    // 配置项(Wi-Fi 凭据、Thread dataset)。没有时返回空字符串。
    std::string GetSetting(const std::string & key) const;
    bool SetSetting(const std::string & key, const std::string & value);

private:
    sqlite3 * mDatabase = nullptr;
};

} // namespace m2m
